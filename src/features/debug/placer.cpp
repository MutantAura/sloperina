#include "features/debug/placer.hpp"

#include <cmath>

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "features/link/position.hpp"
#include "game/actors.hpp"
#include "game/camera.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/input.hpp"
#include "render/overlay3d.hpp"

extern "C" {
#include "game/generated/data.h"
}

namespace gz::features {

namespace {

constinit PlacerFeature g_placer{};

}  // namespace

PlacerFeature& placer_feature() noexcept { return g_placer; }

void PlacerFeature::start(PlacerMode m, std::string_view actor_name) noexcept {
  mode = m;
  spawn_actor.assign(actor_name);
  hide_ui = false;
  place_idx_ = 0;
  if (auto p = game::link_drawn_pos(); p.has_value())
    cursor = *p;
  if (auto cur = game::CameraSteer::read_pose(); cur.has_value())
    (void)game::camera_steer().attach(*cur);
}

void PlacerFeature::stop() noexcept {
  if (mode == PlacerMode::Off)
    return;
  mode = PlacerMode::Off;
  game::camera_steer().detach();
}

void PlacerFeature::on_input(platform::InputArbitrator& arb) noexcept {
  if (mode != PlacerMode::Off)
    arb.freecam_game = true;
}

void PlacerFeature::on_frame(bool menu_open) noexcept {
  if (mode == PlacerMode::Off)
    return;

  const auto& inp = platform::npad_input();
  const u32 held = inp.held();
  const u32 trig = held & ~prev_buttons_;
  prev_buttons_ = held;

  if (!menu_open) {
    if ((trig & app::btn::B) != 0) {
      stop();
      return;
    }
    if ((trig & app::btn::R3) != 0)
      hide_ui = !hide_ui;

    const auto st = inp.sticks();
    const f32 lx = static_cast<f32>(st.lx) / 32767.0f;
    const f32 ly = static_cast<f32>(st.ly) / 32767.0f;
    const f32 spd = 0.5f;
    if (std::fabs(lx) > 0.15f)
      cursor.x += lx * spd;
    if (std::fabs(ly) > 0.15f)
      cursor.z -= ly * spd;
    if ((held & app::btn::ZR) != 0)
      cursor.y += spd;
    if ((held & app::btn::ZL) != 0)
      cursor.y -= spd;
    if ((held & app::btn::L) != 0)
      yaw_deg -= 3.0f;
    if ((held & app::btn::R) != 0)
      yaw_deg += 3.0f;

    // Terrain snap via phive_ground_cast when not holding ZL/ZR.
    if (((held & (app::btn::ZL | app::btn::ZR)) == 0) &&
        (std::fabs(lx) > 0.15f || std::fabs(ly) > 0.15f)) {
      if (auto hit = game::phive_ground_cast({cursor.x, cursor.y + 4.0f, cursor.z},
                                             {cursor.x, cursor.y - 8.0f, cursor.z});
          hit.has_value()) {
        cursor.y = hit->pos.y;
      }
    }

    if ((trig & app::btn::A) != 0) {
      if (mode == PlacerMode::Place && !spawn_actor.empty()) {
        (void)game::actor_spawn(spawn_actor.view(), cursor, yaw_deg);
      } else if (mode == PlacerMode::Explore || mode == PlacerMode::Look) {
        if (take_link || mode == PlacerMode::Look)
          position_feature().goto_pos(cursor.x, cursor.y, cursor.z);
      }
    }

    // Orbit camera around cursor.
    game::CameraPose pose{};
    pose.at = {cursor.x, cursor.y + 1.0, cursor.z};
    pose.eye = {cursor.x, cursor.y + 6.0, cursor.z + 8.0};
    game::camera_steer().set_pose(pose);
  }
  game::camera_steer().tick_frozen();
}

void PlacerFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (mode == PlacerMode::Off || hide_ui)
    return;
  ov.ring({cursor.x, cursor.y + 0.06f, cursor.z}, 0.6f, 20, 0xFF40FF80u, false, 2.0f);
  ov.beam(cursor, 0.12f, 6.0f, 0xCC40FF80u, false, 1.5f);
  const f32 rad = yaw_deg * (3.14159265f / 180.0f);
  ov.line({cursor.x, cursor.y + 0.2f, cursor.z},
          {cursor.x + std::sin(rad) * 1.2f, cursor.y + 0.2f, cursor.z + std::cos(rad) * 1.2f},
          0xFFFFD040u, false, 2.5f);
}

void PlacerFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& s) {
    s.action("explorer", [this]() noexcept { start(PlacerMode::Explore); })
        .hint("fly around the map and place Link");
  });
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("actors", [this](app::MenuBuilder& m) {
      m.action("browse currently loaded actors", [this]() noexcept { start(PlacerMode::Look); })
          .hint("point the camera beam at loaded actors");
    });
  });
}

void PlacerFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("explorer_take_link", take_link);
}

bool PlacerFeature::on_remote(std::string_view cmd, std::string_view args,
                              StringSink& out) noexcept {
  if (cmd != "placer")
    return false;
  if (args == "off") {
    stop();
    out.append("off");
    return true;
  }
  if (args == "explore") {
    start(PlacerMode::Explore);
    out.append("explore");
    return true;
  }
  if (!args.empty()) {
    start(PlacerMode::Place, args);
    out.append("place");
    return true;
  }
  out.append(mode == PlacerMode::Off ? "off" : "active");
  return true;
}

}  // namespace gz::features
