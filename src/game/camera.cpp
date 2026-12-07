#include "game/camera.hpp"

#include "game/env.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {
constexpr u32 kCameraManagerCamera = 0x68;
constexpr u32 kCameraViewProjOff = 0xC0;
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
  return to_optional(env.ptr(cam).read_at<Mat44>(kCameraViewProjOff));
}

}  // namespace gz::game
