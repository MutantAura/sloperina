#include "game/camera.hpp"

// TODO(PORT_TODO PT-09): L2->L4 layer violation — accept game::GameEnv instead of app::runtime_state().
// TODO(PORT_TODO PT-11): Chain camera pointer dereferences with GamePtr<T>::follow().
#include "app/runtime.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {
constexpr u32 kCameraManagerCamera = 0x68;
constexpr u32 kCameraViewProjOff = 0xC0;
}  // namespace

uptr active_camera() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->camera_ptr)
    return 0;
  auto& mem = platform::safe_mem();
  auto mgr = mem.read_ptr(rt.main_base + rt.build->camera_ptr);
  if (!mgr.has_value() || *mgr < 0x1000u)
    return 0;
  auto cam = mem.read_ptr(*mgr + kCameraManagerCamera);
  return (cam.has_value() && *cam >= 0x1000u) ? *cam : 0;
}

std::optional<Mat44> camera_view_proj() noexcept {
  const uptr cam = active_camera();
  if (!cam)
    return std::nullopt;
  auto vp = platform::safe_mem().read<Mat44>(cam + kCameraViewProjOff);
  return vp.has_value() ? std::optional<Mat44>(*vp) : std::nullopt;
}

}  // namespace gz::game
