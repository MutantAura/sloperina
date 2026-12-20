#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "features/link/position.hpp"

namespace gz::features {

// Cucco drowning test (debug > tests > cucco tests > Try to Drown): with Link holding a cucco in
// child Kakariko, it takes him to the well's ledge facing the water (unless `move` is off), sets the
// cucco down into the water with A, presses A again as it falls past the grab height, and watches
// whether it goes on drowning in his hands. Caught but not drowning, it sets it down again, up to
// three times. The result goes to the log ("cucco test: ...") and on screen. Its A presses go
// through the input arbitrator's test layer; it waits while the menu is open. It moves Link through
// the position save slot and puts the slot back when it stops.
class CuccoTestFeature final : public app::Feature {
 public:
  constexpr CuccoTestFeature() noexcept = default;

  void on_frame(bool menu_open) noexcept override;
  void on_frame_end() noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;

  // Starts it, or stops it while it runs.
  void toggle() noexcept;
  bool running() const noexcept { return state_ != State::Off; }

  bool move = true;  // take Link to the well's ledge first

 private:
  enum class State : u8 { Off, Move, Settle, Start, SetDown, Fall, Grab };

  void frame_move() noexcept;
  void frame_settle(Vec3 link) noexcept;
  void frame_set_down() noexcept;
  void frame_grab() noexcept;

  bool find_held() noexcept;
  bool held() const noexcept;
  bool cucco_at(Vec3& out) const noexcept;
  void drown_state(FixedString<48>& out) noexcept;
  void press_a() noexcept;
  void move_link(Vec3 p) noexcept;
  void go(State s) noexcept;
  void stop(std::string_view why) noexcept;

  State state_ = State::Off;
  uptr cucco_ = 0;
  i32 frames_ = 0;    // frames in the current state
  i32 tries_ = 0;     // catches that did not drown
  i32 press_left_ = 0;
  bool pressing_ = false;
  // Move state:
  Vec3 way_[3]{};
  i32 way_n_ = 0;
  i32 way_at_ = 0;
  Vec3 cur_{};
  // Per-state counters (lost / attempts / presses / drowning):
  i32 count_ = 0;
  // Grab state:
  f32 grab_y_ = 0.0f;
  PositionFeature::SlotCopy kept_slot_{};
  bool slot_kept_ = false;
};

extern constinit CuccoTestFeature g_cuccotest;
inline CuccoTestFeature& cuccotest_feature() noexcept { return g_cuccotest; }

}  // namespace gz::features
