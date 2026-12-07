#pragma once

#include <optional>
#include <string_view>

#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/triple_buffer.hpp"
#include "core/types.hpp"

namespace gz::render {

struct OverlayLine {
  Vec3 a{};
  Vec3 b{};
  u32 rgba = 0xFFFFFFFFu;
  f32 width = 2.0f;
  bool depth_test = true;
  bool xray = false;
};

struct OverlayTri {
  Vec3 a{};
  Vec3 b{};
  Vec3 c{};
  u32 rgba = 0x80FFFFFFu;
  bool depth_test = true;
  bool xray = false;
};

struct OverlayBar {
  uptr id = 0;
  Vec3 base_pos{};
  Vec3 world_pos{};
  i32 hp = 0;
  i32 max_hp = 0;
  f32 hp_frac = 1.0f;
  f32 trail_frac = 1.0f;
  u32 fill_rgba = 0xD02B21FFu;
  u32 trail_rgba = 0xF5DB9EFFu;
  i32 probe_slot = -1;
  bool xray = false;
  FixedString<32> label{};
};

struct OverlayLabel {
  Vec3 pos{};
  u32 rgba = 0xFFFFFFFFu;
  FixedString<32> text{};
};

struct GpuOccluder {
  Vec3 center{};
  Vec3 half_extents{};
};

inline constexpr usize kMaxOverlayLines = 2048;
inline constexpr usize kMaxOverlayTris = 512;
inline constexpr usize kMaxOverlayBars = 32;
inline constexpr usize kMaxOverlayLabels = 64;
inline constexpr usize kMaxOverlayOccluders = 4;

struct Overlay3DList {
  Mat44 view_proj{};
  bool has_camera = false;
  FixedVec<OverlayLine, kMaxOverlayLines> lines{};
  FixedVec<OverlayTri, kMaxOverlayTris> tris{};
  FixedVec<OverlayBar, kMaxOverlayBars> bars{};
  FixedVec<OverlayLabel, kMaxOverlayLabels> labels{};
  FixedVec<GpuOccluder, kMaxOverlayOccluders> occluders{};

  void clear() noexcept {
    has_camera = false;
    lines.clear();
    tris.clear();
    bars.clear();
    labels.clear();
    occluders.clear();
  }
};

struct ProjectedLine {
  Vec2 a{};
  Vec2 b{};
  f32 za = 0.0f;
  f32 zb = 0.0f;
};

// Unified 3D world-space overlay builder shared by all visualization features.
class Overlay3D {
 public:
  constexpr explicit Overlay3D(Overlay3DList& list) noexcept : list_(list) {}

  void set_camera(const Mat44& view_proj) noexcept {
    list_.view_proj = view_proj;
    list_.has_camera = true;
  }

  void line(Vec3 a, Vec3 b, u32 rgba, bool depth_test = true, f32 width = 2.0f,
            bool xray = false) noexcept;
  void tri(Vec3 a, Vec3 b, Vec3 c, u32 rgba, bool depth_test = true, bool xray = false) noexcept;
  void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, u32 rgba, bool depth_test = true,
            bool xray = false) noexcept;
  void box(Vec3 lo, Vec3 hi, u32 rgba, bool depth_test = true, f32 width = 2.0f,
           bool xray = false) noexcept;
  void ring(Vec3 center, f32 radius, u32 segments, u32 rgba, bool depth_test = true,
            f32 width = 2.0f, bool xray = false) noexcept;
  void beam(Vec3 base, f32 radius, f32 height, u32 rgba, bool depth_test = true,
            f32 width = 2.0f, bool xray = false) noexcept;
  void bar(const OverlayBar& b) noexcept;
  void label(Vec3 pos, std::string_view text, u32 rgba) noexcept;
  void occluder(Vec3 center, Vec3 half_extents) noexcept;

  usize line_count() const noexcept { return list_.lines.size(); }
  usize tri_count() const noexcept { return list_.tris.size(); }
  usize bar_count() const noexcept { return list_.bars.size(); }
  usize label_count() const noexcept { return list_.labels.size(); }
  usize occluder_count() const noexcept { return list_.occluders.size(); }

 private:
  Overlay3DList& list_;
};

// Projects a world-space point into pixel coordinates (returns nullopt if behind near plane).
std::optional<Vec2> project_world_point(const Mat44& vp, Vec3 world, i32 screen_w,
                                        i32 screen_h) noexcept;

// Clips a 3D segment against the camera near plane (w >= eps) and projects to pixel space + NDC depth.
std::optional<ProjectedLine> clip_and_project_line(const Mat44& vp, Vec3 a, Vec3 b, i32 screen_w,
                                                   i32 screen_h) noexcept;

TripleBuffer<Overlay3DList>& overlay3d_channel() noexcept;

}  // namespace gz::render
