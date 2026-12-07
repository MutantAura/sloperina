#include "game/camera.hpp"

#include <array>

#include "game/env.hpp"
#include "platform/libc_imports.hpp"
#include "platform/memory.hpp"

extern "C" float sinf(float x);
extern "C" float cosf(float x);
extern "C" float tanf(float x);

namespace gz::game {

namespace {

f32 fast_sqrtf(f32 v) noexcept {
  if (v <= 0.0f)
    return 0.0f;
#if defined(__aarch64__)
  f32 r;
  __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(v));
  return r;
#else
  return __builtin_sqrtf(v);
#endif
}

constexpr u32 kCameraManagerCamera = 0x68;
constexpr u32 kCameraMatrixOff = 0x08;
constexpr u32 kCameraEyeFOff = 0x38;
constexpr u32 kCameraAtFOff = 0x44;
constexpr u32 kCameraUpFOff = 0x50;
constexpr u32 kCameraEyeDOff = 0x60;
constexpr u32 kCameraAtDOff = 0x78;
constexpr u32 kCameraSpan = 0x90;
constexpr u32 kCameraNearOff = 0x128;
constexpr u32 kCameraFarOff = 0x12C;
constexpr u32 kCameraFovYOff = 0x130;
constexpr u32 kCameraAspectOff = 0x140;
constexpr f32 kDefaultNear = 0.1f;
constexpr f32 kDefaultFar = 25000.0f;

constexpr usize kVtMatrixA = 4;
constexpr usize kVtMatrixB = 11;
constexpr usize kVtBefore = 2;
constexpr usize kVtCopy = 40;

constinit CameraSteer g_camera_steer{};
constinit std::array<uptr, kVtBefore + kVtCopy> g_fake_vt{};

void write_pose_to_cam(uptr cam, const CameraPose& p) noexcept {
  const auto& env = active_env();
  if (!env)
    return;
  auto cp = env.ptr(cam);
  (void)cp.at_offset<std::array<f64, 3>>(kCameraEyeDOff).write(p.eye);
  (void)cp.at_offset<std::array<f64, 3>>(kCameraAtDOff).write(p.at);
  const Vec3 ef{static_cast<f32>(p.eye[0]), static_cast<f32>(p.eye[1]), static_cast<f32>(p.eye[2])};
  const Vec3 af{static_cast<f32>(p.at[0]), static_cast<f32>(p.at[1]), static_cast<f32>(p.at[2])};
  (void)cp.at_offset<Vec3>(kCameraEyeFOff).write(ef);
  (void)cp.at_offset<Vec3>(kCameraAtFOff).write(af);
  (void)cp.at_offset<Vec3>(kCameraUpFOff).write(p.up);
}

}  // namespace

uptr active_camera() noexcept {
  const auto& env = active_env();
  if (!env || !env.build->camera_ptr)
    return 0;
  auto cam = env.main_ptr(env.build->camera_ptr)
                 .follow()
                 .and_then([](auto mgr) { return mgr.follow(kCameraManagerCamera); });
  return cam.has_value() ? cam->addr() : 0;
}

std::optional<Mat44> camera_view_proj() noexcept {
  const auto& env = active_env();
  const uptr cam = active_camera();
  if (!cam || !env)
    return std::nullopt;
  if (!env.mem->is_mapped(cam + kCameraEyeFOff, kCameraAspectOff - kCameraEyeFOff + 4u,
                          platform::MemPerm::Read)) {
    return std::nullopt;
  }
  auto cp = env.ptr(cam);
  auto pos = cp.read_at<Vec3>(kCameraEyeFOff);
  auto look = cp.read_at<Vec3>(kCameraAtFOff);
  auto fov = cp.read_at<f32>(kCameraFovYOff);
  auto aspect = cp.read_at<f32>(kCameraAspectOff);
  if (!pos.has_value() || !look.has_value() || !fov.has_value() || !aspect.has_value())
    return std::nullopt;
  if (!(*fov > 0.1f && *fov < 3.0f) || !(*aspect > 0.5f && *aspect < 4.0f))
    return std::nullopt;

  const Vec3 df{look->x - pos->x, look->y - pos->y, look->z - pos->z};
  const f32 flen = fast_sqrtf(df.x * df.x + df.y * df.y + df.z * df.z);
  if (flen < 1e-4f)
    return std::nullopt;
  const Vec3 fwd{df.x / flen, df.y / flen, df.z / flen};

  // right = normalize(forward x world_up), matching master view.c
  const f32 rlen = fast_sqrtf(fwd.z * fwd.z + fwd.x * fwd.x);
  if (rlen < 1e-4f)
    return std::nullopt;
  const Vec3 right{-fwd.z / rlen, 0.0f, fwd.x / rlen};
  // up = right x forward
  const Vec3 up{
      right.y * fwd.z - right.z * fwd.y,
      right.z * fwd.x - right.x * fwd.z,
      right.x * fwd.y - right.y * fwd.x,
  };

  const f32 tan_y = tanf(*fov * 0.5f);
  const f32 tan_x = tan_y * (*aspect);
  if (!(tan_x > 1e-4f) || !(tan_y > 1e-4f))
    return std::nullopt;

  const f32 near_raw = cp.read_at<f32>(kCameraNearOff).value_or(kDefaultNear);
  const f32 far_raw = cp.read_at<f32>(kCameraFarOff).value_or(kDefaultFar);
  const bool sane =
      near_raw > 0.001f && near_raw < 10.0f && far_raw > near_raw * 10.0f && far_raw < 1e7f;
  const f32 near_p = sane ? near_raw : kDefaultNear;
  const f32 far_p = sane ? far_raw : kDefaultFar;
  const f32 span = far_p / (far_p - near_p);

  const f32 inv_tx = 1.0f / tan_x;
  const f32 inv_ty = 1.0f / tan_y;
  const f32 rx = right.x * inv_tx, ry = right.y * inv_tx, rz = right.z * inv_tx;
  const f32 ux = up.x * inv_ty, uy = up.y * inv_ty, uz = up.z * inv_ty;
  const f32 dot_r = rx * pos->x + ry * pos->y + rz * pos->z;
  const f32 dot_u = ux * pos->x + uy * pos->y + uz * pos->z;
  const f32 dot_f = fwd.x * pos->x + fwd.y * pos->y + fwd.z * pos->z;

  Mat44 vp{};
  vp.m[0][0] = rx;
  vp.m[0][1] = ry;
  vp.m[0][2] = rz;
  vp.m[0][3] = -dot_r;
  vp.m[1][0] = ux;
  vp.m[1][1] = uy;
  vp.m[1][2] = uz;
  vp.m[1][3] = -dot_u;
  vp.m[2][0] = span * fwd.x;
  vp.m[2][1] = span * fwd.y;
  vp.m[2][2] = span * fwd.z;
  vp.m[2][3] = -span * (dot_f + near_p);
  vp.m[3][0] = fwd.x;
  vp.m[3][1] = fwd.y;
  vp.m[3][2] = fwd.z;
  vp.m[3][3] = -dot_f;
  return vp;
}

CameraSteer& camera_steer() noexcept { return g_camera_steer; }

std::optional<CameraPose> CameraSteer::read_pose() noexcept {
  const auto& env = active_env();
  const uptr cam = active_camera();
  if (!cam || !env)
    return std::nullopt;
  auto cp = env.ptr(cam);
  auto eye = cp.read_at<std::array<f64, 3>>(kCameraEyeDOff);
  auto at = cp.read_at<std::array<f64, 3>>(kCameraAtDOff);
  auto up = cp.read_at<Vec3>(kCameraUpFOff);
  if (!eye.has_value() || !at.has_value() || !up.has_value())
    return std::nullopt;
  return CameraPose{*eye, *at, *up};
}

std::array<f64, 3> CameraSteer::look_at_from_angles(const std::array<f64, 3>& eye, f32 yaw,
                                                    f32 pitch) noexcept {
  const f64 cp = cosf(pitch);
  return {
      eye[0] + static_cast<f64>(sinf(yaw)) * cp,
      eye[1] + static_cast<f64>(sinf(pitch)),
      eye[2] + static_cast<f64>(cosf(yaw)) * cp,
  };
}

void CameraSteer::on_build_matrix(uptr cam, f32* out) noexcept {
  auto& self = g_camera_steer;
  ++self.matrix_calls_;
  if (cam == self.hooked_cam_) {
    const auto out_addr = reinterpret_cast<uptr>(out);
    if (out_addr > cam && out_addr - cam < 0x100u)
      self.matrix_off_ = out_addr - cam;
    write_pose_to_cam(cam, self.pose_);
  }
  if (self.own_matrix_)
    self.own_matrix_(cam, out);
}

bool CameraSteer::attach(const CameraPose& initial) noexcept {
  const auto& env = active_env();
  const uptr cam = active_camera();
  if (!cam || !env)
    return false;
  if (hooked_cam_ == cam) {
    pose_ = initial;
    return true;
  }
  if (hooked_cam_ != 0)
    detach();

  if (!env.mem->is_mapped(cam, kCameraSpan, platform::MemPerm::ReadWrite))
    return false;
  auto vt = env.ptr<uptr>(cam).read();
  if (!vt.has_value() || (*vt & 7u) != 0)
    return false;
  const uptr vt_start = *vt - kVtBefore * sizeof(uptr);
  if (!env.mem->is_mapped(vt_start, sizeof(g_fake_vt), platform::MemPerm::Read))
    return false;

  for (usize i = 0; i < g_fake_vt.size(); ++i) {
    auto slot = env.ptr<uptr>(vt_start + i * sizeof(uptr)).read();
    if (!slot.has_value())
      return false;
    g_fake_vt[i] = *slot;
  }
  const uptr fn_a = g_fake_vt[kVtBefore + kVtMatrixA];
  const uptr fn_b = g_fake_vt[kVtBefore + kVtMatrixB];
  if (!fn_a || fn_a != fn_b)
    return false;

  if (auto cur = read_pose(); cur.has_value()) {
    game_view_ = *cur;
    game_view_kept_ = true;
  }
  own_vt_ = *vt;
  own_matrix_ = reinterpret_cast<void (*)(uptr, f32*)>(fn_a);
  g_fake_vt[kVtBefore + kVtMatrixA] = reinterpret_cast<uptr>(&CameraSteer::on_build_matrix);
  g_fake_vt[kVtBefore + kVtMatrixB] = reinterpret_cast<uptr>(&CameraSteer::on_build_matrix);

  pose_ = initial;
  const uptr fake_vt_addr = reinterpret_cast<uptr>(&g_fake_vt[kVtBefore]);
  if (!env.ptr<uptr>(cam).write(fake_vt_addr).has_value())
    return false;

  hooked_cam_ = cam;
  matrix_calls_ = 0;
  last_tick_calls_ = 0;
  return true;
}

void CameraSteer::detach() noexcept {
  if (!hooked_cam_)
    return;
  const auto& env = active_env();
  if (env && env.mem->is_mapped(hooked_cam_, kCameraSpan, platform::MemPerm::ReadWrite)) {
    const uptr fake_vt_addr = reinterpret_cast<uptr>(&g_fake_vt[kVtBefore]);
    if (auto cur_vt = env.ptr<uptr>(hooked_cam_).read();
        cur_vt.has_value() && *cur_vt == fake_vt_addr) {
      (void)env.ptr<uptr>(hooked_cam_).write(own_vt_);
      if (game_view_kept_) {
        write_pose_to_cam(hooked_cam_, game_view_);
        if (own_matrix_)
          own_matrix_(hooked_cam_, reinterpret_cast<f32*>(hooked_cam_ + matrix_off_));
      }
    }
  }
  hooked_cam_ = 0;
  own_vt_ = 0;
  own_matrix_ = nullptr;
  game_view_kept_ = false;
}

void CameraSteer::tick_frozen() noexcept {
  if (!hooked_cam_ || !own_matrix_)
    return;
  if (matrix_calls_ == last_tick_calls_) {
    write_pose_to_cam(hooked_cam_, pose_);
    own_matrix_(hooked_cam_, reinterpret_cast<f32*>(hooked_cam_ + matrix_off_));
  }
  last_tick_calls_ = matrix_calls_;
}

}  // namespace gz::game
