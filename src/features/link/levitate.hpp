#pragma once

#include <array>
#include <string_view>

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

enum class LinkRecordStatus : u8 {
  None = 0,
  Ready = 1,
};

class LevitateFeature final : public app::Feature {
 public:
  static constexpr f64 kPhysY = 0.585;

  void on_input(platform::InputArbitrator& arb) noexcept override;
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool remote_levitate(std::string_view args, StringSink& out) noexcept;

  // Physics record API shared by position, divetest, and remake.
  LinkRecordStatus record_status() noexcept;
  bool record_move(f64 x, f64 y, f64 z, f32 face_vx, f32 face_vz, i32 settle_frames) noexcept;
  bool record_turn(f64 radians) noexcept;
  void record_resync() noexcept;

  bool floating() const noexcept { return active; }
  std::string_view state_text() noexcept;
  void drop() noexcept;

  bool enabled = false;
  bool active = false;
  bool no_collision = true;  // "through walls"
  i32 speed = 4;             // vertical rise/sink, units/s
  i32 move_speed = 6;        // horizontal stick, units/s

 private:
  uptr ensure_record() noexcept;
  bool record_at_follows_link(uptr addr) const noexcept;
  bool record_follows_link() const noexcept;
  void write_record(uptr addr, f64 x, f64 y, f64 z, f32 vx, f32 vy, f32 vz,
                    bool write_motion) noexcept;
  void mark_written() noexcept {
    last_written_[0] = pos_x_;
    last_written_[1] = pos_y_;
    last_written_[2] = pos_z_;
  }
  void float_start() noexcept;
  void float_step(f64 dt, bool menu_open) noexcept;
  void steer(f64 dt) noexcept;
  void respect_walls(f64 cx, f64 cz) noexcept;
  void track_frozen(f64 cx, f64 cy, f64 cz, Vec3 drawn) noexcept;
  void speed_step() noexcept;
  void walls_stop() noexcept;
  void walls_step(f64 dt, bool double_speed) noexcept;
  void protect_landing(bool menu_open) noexcept;
  bool changing_map() noexcept;
  bool in_exit_zone() noexcept;
  void handle_toggle(bool menu_open) noexcept;
  f64 frame_seconds() noexcept;

  int vertical_input() const noexcept;
  void read_stick(f64& sx, f64& sy) const noexcept;
  bool read_camera_forward(f64& fx, f64& fz) const noexcept;
  bool stick_way(f64& ux, f64& uz, f64& tilt) const noexcept;

  // Physics record state.
  uptr record_ = 0;
  bool record_has_motion_ = false;
  i32 hold_frames_ = 0;
  u64 last_tick_ = 0;

  // Levitate state.
  f64 controller_y_offset_ = kPhysY;
  uptr float_actor_ = 0;
  uptr landing_actor_ = 0;
  u32 landed_frames_ = 0;
  bool phasing_ = false;
  bool moving_link_ = false;
  f64 pos_x_ = 0.0;
  f64 pos_y_ = 0.0;
  f64 pos_z_ = 0.0;
  f64 vel_x_ = 0.0;
  f64 vel_y_ = 0.0;
  f64 vel_z_ = 0.0;
  f64 heading_x_ = 0.0;
  f64 heading_z_ = 0.0;
  f64 wall_x_ = 0.0;
  f64 wall_z_ = 0.0;
  f64 wall_until_ = 0.0;
  std::array<std::array<f64, 2>, 2> past_headings_{};
  f64 next_heading_sample_ = 0.0;
  f64 float_clock_ = 0.0;
  std::array<f64, 3> last_written_{};
  Vec3 last_drawn_{};
  i32 frozen_frames_ = 0;
  i32 float_trace_ = 0;  // frames of this float logged
  i32 speed_trace_ = 0;
  i32 walls_trace_ = 0;

  // 2x speed state.
  bool speed_known_ = false;
  f64 speed_x_ = 0.0;
  f64 speed_z_ = 0.0;

  // Walk-through-walls state.
  bool walls_known_ = false;
  f64 walls_x_ = 0.0;
  f64 walls_z_ = 0.0;
  bool walls_wrote_ = false;
  Vec3 walls_drawn_{};
  f64 walls_dir_x_ = 0.0;
  f64 walls_dir_z_ = 0.0;
  f64 held_back_for_ = 0.0;
  bool walking_through_ = false;
  f64 phase_y_ = 0.0;

  // Exit-zone / map-change tracking.
  bool in_exit_ = false;
  i32 exit_zone_ = -1;  // the zone in_exit_zone() last found Link in
  FixedString<64> seen_next_{};
  FixedString<64> seen_map_{};
  u32 map_change_frame_ = 0;
};

extern constinit LevitateFeature g_levitate;
inline LevitateFeature& levitate_feature() noexcept { return g_levitate; }

}  // namespace gz::features
