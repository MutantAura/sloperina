#include "render/overlay3d.hpp"

extern "C" float cosf(float);
extern "C" float sinf(float);

namespace gz::render {

namespace {
constinit TripleBuffer<Overlay3DList> g_overlay3d_channel{};
constexpr f32 kPi = 3.14159265358979323846f;
constexpr f32 kNearClipW = 0.05f;
}  // namespace

TripleBuffer<Overlay3DList>& overlay3d_channel() noexcept { return g_overlay3d_channel; }

void Overlay3D::line(Vec3 a, Vec3 b, u32 rgba, bool depth_test, f32 width, bool xray) noexcept {
  (void)list_.lines.push_back(OverlayLine{a, b, rgba, width, depth_test, xray});
}

void Overlay3D::tri(Vec3 a, Vec3 b, Vec3 c, u32 rgba, bool depth_test, bool xray) noexcept {
  (void)list_.tris.push_back(OverlayTri{a, b, c, rgba, depth_test, xray});
}

void Overlay3D::quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, u32 rgba, bool depth_test,
                     bool xray) noexcept {
  tri(a, b, c, rgba, depth_test, xray);
  tri(a, c, d, rgba, depth_test, xray);
}

void Overlay3D::box(Vec3 lo, Vec3 hi, u32 rgba, bool depth_test, f32 width, bool xray) noexcept {
  const Vec3 c[8] = {
      {lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z},
      {lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z},
  };
  constexpr int edges[12][2] = {
      {0, 1}, {1, 2}, {2, 3}, {3, 0},
      {4, 5}, {5, 6}, {6, 7}, {7, 4},
      {0, 4}, {1, 5}, {2, 6}, {3, 7},
  };
  for (const auto& e : edges)
    line(c[e[0]], c[e[1]], rgba, depth_test, width, xray);
}

void Overlay3D::ring(Vec3 center, f32 radius, u32 segments, u32 rgba, bool depth_test, f32 width,
                     bool xray) noexcept {
  if (segments < 3)
    segments = 3;
  if (segments > 64)
    segments = 64;
  for (u32 i = 0; i < segments; ++i) {
    const f32 a0 = (2.0f * kPi * static_cast<f32>(i)) / static_cast<f32>(segments);
    const f32 a1 = (2.0f * kPi * static_cast<f32>(i + 1)) / static_cast<f32>(segments);
    const Vec3 p0{center.x + cosf(a0) * radius, center.y, center.z + sinf(a0) * radius};
    const Vec3 p1{center.x + cosf(a1) * radius, center.y, center.z + sinf(a1) * radius};
    line(p0, p1, rgba, depth_test, width, xray);
  }
}

void Overlay3D::beam(Vec3 base, f32 radius, f32 height, u32 rgba, bool depth_test, f32 width,
                     bool xray) noexcept {
  ring(base, radius, 16, rgba, depth_test, width, xray);
  line(base, {base.x, base.y + height, base.z}, rgba, depth_test, width, xray);
}

void Overlay3D::bar(const OverlayBar& b) noexcept { (void)list_.bars.push_back(b); }

void Overlay3D::label(Vec3 pos, std::string_view text, u32 rgba) noexcept {
  OverlayLabel l{};
  l.pos = pos;
  l.rgba = rgba;
  l.text.assign(text);
  (void)list_.labels.push_back(l);
}

void Overlay3D::occluder(Vec3 center, Vec3 half_extents) noexcept {
  (void)list_.occluders.push_back(GpuOccluder{center, half_extents});
}

std::optional<Vec2> project_world_point(const Mat44& vp, Vec3 world, i32 screen_w,
                                        i32 screen_h) noexcept {
  const Vec4 clip = vp.mul({world.x, world.y, world.z, 1.0f});
  if (clip.w <= 0.001f)
    return std::nullopt;
  const f32 inv_w = 1.0f / clip.w;
  const f32 ndc_x = clip.x * inv_w;
  const f32 ndc_y = clip.y * inv_w;
  const f32 px = (ndc_x * 0.5f + 0.5f) * static_cast<f32>(screen_w);
  const f32 py = (0.5f - ndc_y * 0.5f) * static_cast<f32>(screen_h);
  return Vec2{px, py};
}

std::optional<ProjectedLine> clip_and_project_line(const Mat44& vp, Vec3 a, Vec3 b, i32 screen_w,
                                                   i32 screen_h) noexcept {
  Vec4 ca = vp.mul({a.x, a.y, a.z, 1.0f});
  Vec4 cb = vp.mul({b.x, b.y, b.z, 1.0f});
  if (ca.w < kNearClipW && cb.w < kNearClipW)
    return std::nullopt;
  if (ca.w < kNearClipW) {
    const f32 t = (kNearClipW - ca.w) / (cb.w - ca.w);
    ca = {ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t, ca.z + (cb.z - ca.z) * t, kNearClipW};
  } else if (cb.w < kNearClipW) {
    const f32 t = (kNearClipW - cb.w) / (ca.w - cb.w);
    cb = {cb.x + (ca.x - cb.x) * t, cb.y + (ca.y - cb.y) * t, cb.z + (ca.z - cb.z) * t, kNearClipW};
  }
  const f32 inv_a = 1.0f / ca.w;
  const f32 inv_b = 1.0f / cb.w;
  const f32 sw = static_cast<f32>(screen_w);
  const f32 sh = static_cast<f32>(screen_h);
  return ProjectedLine{
      .a = {(ca.x * inv_a * 0.5f + 0.5f) * sw, (0.5f - ca.y * inv_a * 0.5f) * sh},
      .b = {(cb.x * inv_b * 0.5f + 0.5f) * sw, (0.5f - cb.y * inv_b * 0.5f) * sh},
      .za = ca.z * inv_a,
      .zb = cb.z * inv_b,
  };
}

}  // namespace gz::render
