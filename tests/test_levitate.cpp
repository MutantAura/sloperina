#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/binds.hpp"
#include "features/link/levitate.hpp"

using namespace gz;
using namespace gz::features;

namespace {

double g_physics[11]{};
double g_physics2[11]{};
uptr g_motion_record = 0;
u8 g_actor_mem[64]{};
Vec3 g_drawn_pos{};
u32 g_held = 0;
u32 g_pressed = 0;
i32 g_stick_x = 0;
bool g_mapped = true;
bool g_noclip_active = false;
bool g_noclip_avail = true;
int g_noclip_moves = 0;
int g_noclip_restores = 0;
int g_vel_resets = 0;
int g_dist_resets = 0;
bool g_on_ground = false;

uptr stub_motion_record() noexcept { return g_mapped ? g_motion_record : 0; }
bool stub_noclip_begin() noexcept {
  g_noclip_active = g_noclip_avail;
  return g_noclip_active;
}
bool stub_noclip_active() noexcept { return g_noclip_active; }
bool stub_noclip_move(Vec3) noexcept {
  ++g_noclip_moves;
  return g_noclip_avail;
}
void stub_noclip_end() noexcept {
  if (g_noclip_active)
    ++g_noclip_restores;
  g_noclip_active = false;
}
bool stub_reset_vy(uptr) noexcept {
  ++g_vel_resets;
  return g_noclip_avail;
}
bool stub_clear_fall(uptr) noexcept {
  ++g_dist_resets;
  return g_noclip_avail;
}
std::optional<bool> stub_on_ground(uptr) noexcept {
  if (!g_noclip_avail)
    return std::nullopt;
  return g_on_ground;
}
uptr stub_link_actor() noexcept { return reinterpret_cast<uptr>(g_actor_mem); }
std::optional<Vec3> stub_drawn_pos() noexcept { return g_drawn_pos; }
std::optional<Vec2> stub_facing() noexcept { return Vec2{0.0f, 1.0f}; }
std::optional<Vec2> stub_cam_fwd() noexcept { return Vec2{0.0f, -1.0f}; }
bool stub_is_mapped(uptr addr, usize len) noexcept {
  if (!g_mapped)
    return false;
  const uptr p1 = reinterpret_cast<uptr>(g_physics);
  const uptr p2 = reinterpret_cast<uptr>(g_physics2);
  return (addr >= p1 && addr + len <= p1 + sizeof(g_physics)) ||
         (addr >= p2 && addr + len <= p2 + sizeof(g_physics2));
}
u32 cmd_bit(app::Command c) noexcept {
  switch (c) {
    case app::Command::Levitate: return app::btn::L3;
    case app::Command::Rise: return app::btn::X;
    case app::Command::Sink: return app::btn::B;
    case app::Command::Hover: return app::btn::R3;
    default: return 0;
  }
}
bool stub_cmd_held(app::Command c) noexcept {
  const u32 m = cmd_bit(c);
  return m != 0 && (g_held & m) == m;
}
bool stub_cmd_pressed(app::Command c) noexcept {
  return c == app::Command::Levitate && (g_pressed & app::btn::L3) != 0;
}
void stub_sticks(i32& lx, i32& ly) noexcept {
  lx = g_stick_x;
  ly = 0;
}
u64 stub_tick() noexcept { return 100; }
u64 stub_freq() noexcept { return 1000; }

const LevitateTestOps kOps = {
    stub_motion_record, stub_noclip_begin, stub_noclip_active, stub_noclip_move,
    stub_noclip_end,    stub_reset_vy,     stub_clear_fall,    stub_on_ground,
    stub_link_actor,    stub_drawn_pos,    stub_facing,        stub_cam_fwd,
    stub_is_mapped,     stub_cmd_held,     stub_cmd_pressed,   stub_sticks,
    stub_tick,          stub_freq,
};

void sync_drawn() {
  g_drawn_pos = {static_cast<f32>(g_physics[0]),
                 static_cast<f32>(g_physics[1] - LevitateFeature::kPhysY),
                 static_cast<f32>(g_physics[2])};
}

void start_test(LevitateFeature& lev, bool walls) {
  lev.reset_for_test();
  lev.set_test_ops(&kOps);
  std::memset(g_physics, 0, sizeof(g_physics));
  g_physics[1] = 100.0;
  g_mapped = true;
  g_noclip_active = false;
  g_noclip_avail = true;
  g_noclip_moves = g_noclip_restores = 0;
  g_vel_resets = g_dist_resets = 0;
  g_on_ground = false;
  lev.enabled = true;
  lev.active = true;
  lev.no_collision = walls;
  lev.speed = 4;
  lev.move_speed = 6;
  g_held = app::btn::R3;
  g_pressed = 0;
  g_stick_x = 0;
  g_motion_record = reinterpret_cast<uptr>(g_physics);
  sync_drawn();
  lev.start_float_for_test(g_motion_record, false);
}

void step(LevitateFeature& lev) {
  sync_drawn();
  lev.step_float_for_test(1.0 / 30.0, false);
}

}  // namespace

int main() {
  LevitateFeature lev;

  // 1. Hover with zero rise speed, horizontal push-back bypass, stop & resume ascent.
  start_test(lev, true);
  lev.speed = 0;
  g_held = 0;
  for (int i = 0; i < 60; ++i) {
    g_physics[1] -= 0.1;
    step(lev);
    assert(g_physics[1] == 100.0 && g_physics[0] == 0.0 && g_physics[2] == 0.0);
    assert(lev.vel_y_for_test() == 0.0);
  }
  g_stick_x = 32767;
  for (int i = 0; i < 30; ++i) {
    g_physics[0] -= 0.2;
    g_physics[1] -= 0.1;
    step(lev);
  }
  assert(g_physics[0] > 5.0 && g_physics[1] == 100.0);

  // 2. Floor corrections vs downward drift, walls respect when no_collision == false.
  for (int walls = 0; walls <= 1; ++walls) {
    start_test(lev, walls != 0);
    g_physics[1] += 0.4;
    step(lev);
    assert(std::fabs(g_physics[1] - 100.4) < 1e-9);
    g_physics[1] -= 0.6;
    step(lev);
    assert(std::fabs(g_physics[1] - 100.4) < 1e-9);
    for (int i = 0; i < 30; ++i) {
      g_physics[1] += 0.05;
      step(lev);
    }
    assert(std::fabs(g_physics[1] - 101.9) < 1e-9);
  }

  start_test(lev, false);
  g_stick_x = 32767;
  lev.set_heading_state_for_test(1.0, 2.0, 6.0, 6.0);
  g_physics[0] = -0.2;
  g_physics[1] = 100.4;
  step(lev);
  assert(std::fabs(g_physics[0] + 0.2) < 1e-6 && std::fabs(g_physics[1] - 100.4) < 1e-9);

  // 3. Rise, menu freeze, drop restores falling.
  start_test(lev, true);
  g_held = app::btn::X;
  step(lev);
  assert(g_physics[1] > 100.0);
  const double height = g_physics[1];
  lev.step_float_for_test(1.0 / 30.0, true);
  assert(g_physics[1] == height);
  lev.drop();
  g_physics[1] -= 0.5;
  sync_drawn();
  lev.on_frame(false);
  assert(g_physics[1] == height - 0.5);

  // 4. Controller path: noclip move, restore on L3, mode switch, invalid controller, record loss.
  start_test(lev, true);
  lev.on_frame(false);
  assert(g_noclip_active && g_noclip_moves == 1);
  lev.no_collision = false;
  lev.on_frame(false);
  assert(!g_noclip_active && g_noclip_restores == 1);

  start_test(lev, true);
  g_noclip_avail = false;
  lev.on_frame(false);
  assert(!lev.floating() && !g_noclip_active && g_noclip_moves == 0 && g_physics[1] == 100.0);

  start_test(lev, true);
  lev.on_frame(false);
  g_mapped = false;
  lev.on_frame(false);
  assert(!lev.floating() && !g_noclip_active && g_noclip_restores == 1);

  // 5. Direct record resolution, live relocation, missing record.
  start_test(lev, true);
  lev.set_floating_for_test(false, false);
  lev.set_record_for_test(0, false);
  g_pressed = 0;
  assert(lev.record_status() == LinkRecordStatus::Ready &&
         lev.record_for_test() == reinterpret_cast<uptr>(g_physics) &&
         lev.record_has_motion_for_test());

  lev.set_record_for_test(0, false);
  g_pressed = app::btn::L3;
  lev.on_frame(false);
  assert(lev.floating() && lev.moving_link_for_test() && lev.state_text() == "floating");

  g_pressed = 0;
  std::memcpy(g_physics2, g_physics, sizeof(g_physics2));
  double before[11];
  std::memcpy(before, g_physics, sizeof(before));
  g_motion_record = reinterpret_cast<uptr>(g_physics2);
  lev.on_frame(false);
  assert(!lev.floating() && !lev.moving_link_for_test() && !g_noclip_active &&
         lev.record_for_test() == reinterpret_cast<uptr>(g_physics2));
  assert(std::memcmp(before, g_physics, sizeof(before)) == 0);

  g_motion_record = 0;
  assert(lev.record_status() == LinkRecordStatus::None &&
         !lev.record_move(0, 100, 0, 0, 0, 1) && !lev.record_turn(0.1));

  std::printf("test_levitate: all checks passed\n");
  return 0;
}
