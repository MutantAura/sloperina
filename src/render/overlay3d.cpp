#include "render/overlay3d.hpp"

#include <cmath>

namespace gz::render {

namespace {
constexpr f32 kTwoPi = 6.28318530717958647692f;
constinit TripleBuffer<Overlay3DList> g_overlay3d{};
}  // namespace

TripleBuffer<Overlay3DList>& overlay3d_channel() noexcept { return g_overlay3d; }

void Overlay3D::line(Vec3 a, Vec3 b, u32 rgba, bool depth_test) noexcept {
  (void)list_.lines.push_back(OverlayLine{a, b, rgba, depth_test});
}

void Overlay3D::box(Vec3 lo, Vec3 hi, u32 rgba, bool depth_test) noexcept {
  const Vec3 c[8] = {
      {lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z},
      {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z},
  };
  for (int i = 0; i < 4; ++i) {
    const int next = (i + 1) & 3;
    line(c[i], c[next], rgba, depth_test);
    line(c[i + 4], c[next + 4], rgba, depth_test);
    line(c[i], c[i + 4], rgba, depth_test);
  }
}

void Overlay3D::ring(Vec3 center, f32 radius, u32 segments, u32 rgba, bool depth_test) noexcept {
  if (segments < 3 || radius <= 0.0f)
    return;
  if (segments > 48)
    segments = 48;
  Vec3 prev{center.x + radius, center.y, center.z};
  for (u32 i = 1; i <= segments; ++i) {
    const f32 ang = (kTwoPi * static_cast<f32>(i)) / static_cast<f32>(segments);
    const Vec3 cur{center.x + std::cos(ang) * radius, center.y, center.z + std::sin(ang) * radius};
    line(prev, cur, rgba, depth_test);
    prev = cur;
  }
}

void Overlay3D::beam(Vec3 base, f32 radius, f32 height, u32 rgba, bool depth_test) noexcept {
  ring(base, radius, 16, rgba, depth_test);
  line(base, {base.x, base.y + height, base.z}, rgba, depth_test);
}

void Overlay3D::label(Vec3 pos, std::string_view text, u32 rgba) noexcept {
  OverlayLabel lbl{};
  lbl.pos = pos;
  lbl.rgba = rgba;
  lbl.text.assign(text);
  (void)list_.labels.push_back(lbl);
}

std::optional<Vec2> project_world_point(const Mat44& vp, Vec3 world, i32 screen_w,
                                        i32 screen_h) noexcept {
  const Vec4 clip = vp.mul({world.x, world.y, world.z, 1.0f});
  if (clip.w <= 0.001f)
    return std::nullopt;
  const f32 inv_w = 1.0f / clip.w;
  const f32 ndc_x = clip.x * inv_w;
  const f32 ndc_y = clip.y * inv_w;
  const f32 ndc_z = clip.z * inv_w;
  if (ndc_z < -1.0f || ndc_z > 1.0f)
    return std::nullopt;
  return Vec2{
      (ndc_x * 0.5f + 0.5f) * static_cast<f32>(screen_w),
      (0.5f - ndc_y * 0.5f) * static_cast<f32>(screen_h),
  };
}

}  // namespace gz::render
