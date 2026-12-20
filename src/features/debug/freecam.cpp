#include "features/debug/freecam.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "app/binds.hpp"
#include "app/lang.hpp"
#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/math.hpp"
#include "features/debug/hud_util.hpp"
#include "game/camera.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

constexpr f32 kMoveSpeed = 0.15f;  // metres a frame at full tilt
constexpr f32 kFast = 6.0f;        // X held
constexpr f32 kTurnSpeed = 0.045f; // radians a frame
constexpr f32 kPitchMax = 1.5f;
constexpr f64 kBehind = 4.0;       // A: the camera this far behind Link ...
constexpr f64 kAbove = 2.0;        // ... and this far above his feet, looking at him from ...
constexpr f64 kAtHeight = 1.0;     // ... this far up

}  // namespace

constinit FreecamFeature g_freecam{};

void FreecamFeature::aim_at(f64 tx, f64 ty, f64 tz) noexcept {
  const f32 dx = static_cast<f32>(tx - eye_[0]);
  const f32 dy = static_cast<f32>(ty - eye_[1]);
  const f32 dz = static_cast<f32>(tz - eye_[2]);
  yaw_ = std::atan2(dx, dz);
  pitch_ = std::atan2(dy, fast_sqrtf(dx * dx + dz * dz));
}

void FreecamFeature::look_from_angles() noexcept {
  at_ = game::CameraSteer::look_at_from_angles(eye_, yaw_, pitch_);
}

void FreecamFeature::push_view() noexcept { game::camera_steer().set_view(eye_, at_); }

// On from the camera the game shows now; quiet: no notice (the placer gives its own).
bool FreecamFeature::start(bool quiet) noexcept {
  const auto cur = game::CameraSteer::read_pose();
  const uptr cam = game::active_camera();
  if (!cur || !cam || (cam & 7u) != 0) {
    render::post_notice("free camera: no camera found");
    return false;
  }
  auto& steer = game::camera_steer();
  eye_ = cur->eye;
  steer.keep_game_view(cam);
  aim_at(cur->at[0], cur->at[1], cur->at[2]);
  look_from_angles();
  push_view();
  if (!steer.hook()) {
    render::post_notice("free camera: not known for this camera");
    return false;
  }
  enabled = true;
  steer.set_on(true);
  ui_hidden = false;
  control_link = false;
  follow_link = false;
  held_before_ = ~0u;
  platform::log_printf("freecam: on at %.2f %.2f %.2f", eye_[0], eye_[1], eye_[2]);
  if (!quiet)
    render::post_notice("free camera on");
  return true;
}

void FreecamFeature::stop(bool quiet) noexcept {
  auto& steer = game::camera_steer();
  // The game's view back, and built: if its camera is stopped (the world stopped under frame
  // advance) it won't build it.
  steer.restore_game_view();
  steer.set_on(false);
  enabled = false;
  control_link = false;
  follow_link = false;
  steered_ = false;
  ui_ = Ui::None;
  steer.unhook();
  platform::log_printf("freecam: off");
  if (!quiet)
    render::post_notice("free camera off");
}

bool FreecamFeature::set_enabled(bool on) noexcept {
  if (on == enabled)
    return true;
  if (on)
    return start(false);
  stop(false);  // the placer, if it had the camera, sees it's gone and ends
  return true;
}

std::optional<Vec3> FreecamFeature::eye() const noexcept {
  if (!enabled)
    return std::nullopt;
  return Vec3{static_cast<f32>(eye_[0]), static_cast<f32>(eye_[1]), static_cast<f32>(eye_[2])};
}

bool FreecamFeature::steer_begin(std::array<f64, 3>& eye_now, std::array<f64, 3>& at_now) noexcept {
  if (!steered_) {
    steer_was_on_ = enabled;
    if (!enabled && !start(true))
      return false;
    steered_ = true;
  }
  eye_now = eye_;
  at_now = at_;
  return true;
}

void FreecamFeature::steer(const std::array<f64, 3>& eye_to, const std::array<f64, 3>& at_to) noexcept {
  if (!steering())
    return;
  eye_ = eye_to;
  at_ = at_to;
  push_view();
}

void FreecamFeature::steer_end() noexcept {
  if (!steered_)
    return;
  steered_ = false;
  if (!steer_was_on_) {
    stop(true);  // the picture back on Link
    return;
  }
  // Flying again from where the placer's view was.
  aim_at(at_[0], at_[1], at_[2]);
  look_from_angles();
  push_view();
}

void FreecamFeature::set_link_control(bool on) noexcept {
  control_link = on;
  platform::log_printf("freecam: the controller drives %s", on ? "Link" : "the camera");
}

// A: behind Link as he faces, looking at him.
void FreecamFeature::back_to_link() noexcept {
  const auto link = game::link_drawn_pos();
  if (!link)
    return;
  const auto f = game::link_facing().value_or(game::LinkFacing{0.0, 1.0});
  eye_ = {link->x - f.fx * kBehind, link->y + kAbove, link->z - f.fz * kBehind};
  aim_at(link->x, link->y + kAtHeight, link->z);
}

// Following: the camera put back where it is from Link, before the controls move it.
void FreecamFeature::follow_frame() noexcept {
  if (!follow_link)
    return;
  const auto link = game::link_drawn_pos();
  if (!link)
    return;
  eye_ = {link->x + follow_off_[0], link->y + follow_off_[1], link->z + follow_off_[2]};
  look_from_angles();
}

// ... and where it is from him now (the controls may have moved it), kept for the next frame.
void FreecamFeature::keep_follow_off() noexcept {
  if (!follow_link)
    return;
  if (const auto link = game::link_drawn_pos())
    follow_off_ = {eye_[0] - link->x, eye_[1] - link->y, eye_[2] - link->z};
}

void FreecamFeature::on_input(platform::InputArbitrator& arb) noexcept {
  // The game sees no input while the camera has the controller; with Link's, all but L3 and R3
  // once this frame has gone through as Link's.
  arb.freecam_game = enabled && !control_link;
  if (link_frame_)
    arb.hide_from_game |= platform::btn::L3 | platform::btn::R3;
}

void FreecamFeature::on_frame(bool menu_open) noexcept {
  ui_ = Ui::None;
  link_frame_ = false;
  auto& steer = game::camera_steer();
  if (!menu_open && app::binds().triggered(app::Command::Freecam))
    (void)set_enabled(!enabled);
  // No camera now (a map change): hooked again once there is.
  if (!enabled || !steer.hook()) {
    steer.frame_end();
    return;
  }
  if (menu_open || steered_) {
    held_before_ = ~0u;
    steer.frame_end();
    return;
  }
  const auto& inp = platform::npad_input();
  const auto st = platform::sticks_with_remote(inp);
  const u32 held = platform::held_with_remote(inp);
  const u32 pressed = held & ~held_before_;
  held_before_ = held;
  if ((pressed & platform::btn::L3) != 0)  // the camera, or Link (L3: A is Link's own)
    set_link_control(!control_link);
  if ((pressed & platform::btn::R3) != 0)
    ui_hidden = !ui_hidden;
  follow_frame();
  if (control_link) {  // the game has the rest: the camera stays (or goes with him, following)
    link_frame_ = true;
    ui_ = ui_hidden ? Ui::None : Ui::LinkControl;
    push_view();
    steer.frame_end();
    return;
  }
  if ((pressed & platform::btn::Y) != 0) {  // follow Link from here, or stay
    follow_link = !follow_link;
    if (follow_link) {
      follow_link = game::link_drawn_pos().has_value();
      keep_follow_off();
    }
    platform::log_printf("freecam: follow Link %s", follow_link ? "on" : "off");
  }
  ui_ = ui_hidden ? Ui::None : Ui::Full;
  if ((pressed & platform::btn::B) != 0) {
    held_before_ = ~0u;
    (void)set_enabled(false);
    return;
  }
  if ((pressed & platform::btn::A) != 0)
    back_to_link();
  const f32 speed = kMoveSpeed * ((held & platform::btn::X) != 0 ? kFast : 1.0f);
  yaw_ -= stick_axis(st.rx) * kTurnSpeed;
  pitch_ += stick_axis(st.ry) * kTurnSpeed;
  pitch_ = std::clamp(pitch_, -kPitchMax, kPitchMax);
  const f32 fwd = stick_axis(st.ly) * speed;
  const f32 side = stick_axis(st.lx) * speed;
  const f32 sy = std::sin(yaw_);
  const f32 cy = std::cos(yaw_);
  eye_[0] += sy * fwd - cy * side;
  eye_[2] += cy * fwd + sy * side;
  if ((held & platform::btn::DUp) != 0)
    eye_[1] += speed;
  if ((held & platform::btn::DDown) != 0)
    eye_[1] -= speed;
  // Along the view itself, up or down too (at is a metre along the view).
  const f32 zoom = ((held & platform::btn::ZR) != 0 ? speed : 0.0f) -
                   ((held & platform::btn::ZL) != 0 ? speed : 0.0f);
  if (zoom != 0.0f)
    for (usize i = 0; i < 3; ++i)
      eye_[i] += (at_[i] - eye_[i]) * zoom;
  look_from_angles();
  keep_follow_off();  // following: where the controls put it from him is where it stays
  push_view();
  steer.frame_end();
}

void FreecamFeature::on_ui_frame(render::UiFrame& ui) noexcept {
  if (ui_ == Ui::None || !enabled)
    return;
  if (ui_ == Ui::LinkControl) {  // following or not: Y is Link's here, so it isn't said
    show_guide(ui, app::tr("L3 control camera  R3 hide controls"));
    return;
  }
  FixedString<192> bar;
  auto bs = bar.sink();
  const FixedString<8> follow(app::tr(follow_link ? "on" : "off"));
  app::trf(bs,
           "LS move  RS look  d-up/down height  ZL/ZR zoom  X faster  A back to Link\n"  // moving on top
           "Y follow Link: %s  L3 control Link  R3 hide controls  B done",  // L3: what it does next
           follow.c_str());
  show_guide(ui, bar.view());

  // Where the camera is, in a small panel.
  usize row = 0;
  auto& p = begin_hud_panel(ui, app::tr("free camera"), row);
  append_xyz_rows(p, row, app::tr("camera"), eye_);
  p.rows = row;
}

void FreecamFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    // A getter/setter pair: binding `enabled` directly would flip it before set_enabled() ran.
    d.check("free camera", [this]() noexcept { return enabled; },
            [this](bool on) noexcept { (void)set_enabled(on); })
        .log_label("free camera:")
        .to_front();
  });
}

bool FreecamFeature::remote_freecam(std::string_view args, StringSink& out) noexcept {
  bool on = enabled;
  if (app::remote_toggle_flag("freecam", args, on, out))
    (void)set_enabled(on);
  return true;
}

}  // namespace gz::features
