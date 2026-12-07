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
  Vec3 a;
  Vec3 b;
  u32 rgba;
  bool depth_test = true;
};

struct OverlayLabel {
  Vec3 pos;
  u32 rgba;
  FixedString<32> text;
};

inline constexpr usize kMaxOverlayLines = 1024;
inline constexpr usize kMaxOverlayLabels = 64;

struct Overlay3DList {
  Mat44 view_proj{};
  bool has_camera = false;
  FixedVec<OverlayLine, kMaxOverlayLines> lines{};
  FixedVec<OverlayLabel, kMaxOverlayLabels> labels{};

  void clear() noexcept {
    has_camera = false;
    lines.clear();
    labels.clear();
  }
};

// Unified 3D world-space overlay builder shared by all Stage 8 visualization features.
class Overlay3D {
 public:
  constexpr explicit Overlay3D(Overlay3DList& list) noexcept : list_(list) {}

  void set_camera(const Mat44& view_proj) noexcept {
    list_.view_proj = view_proj;
    list_.has_camera = true;
  }

  void line(Vec3 a, Vec3 b, u32 rgba, bool depth_test = true) noexcept;
  void box(Vec3 lo, Vec3 hi, u32 rgba, bool depth_test = true) noexcept;
  void ring(Vec3 center, f32 radius, u32 segments, u32 rgba, bool depth_test = true) noexcept;
  void beam(Vec3 base, f32 radius, f32 height, u32 rgba, bool depth_test = true) noexcept;
  void label(Vec3 pos, std::string_view text, u32 rgba) noexcept;

  usize line_count() const noexcept { return list_.lines.size(); }
  usize label_count() const noexcept { return list_.labels.size(); }

 private:
  Overlay3DList& list_;
};

// Projects a world-space point into pixel coordinates (returns nullopt if behind near plane).
std::optional<Vec2> project_world_point(const Mat44& vp, Vec3 world, i32 screen_w,
                                        i32 screen_h) noexcept;

TripleBuffer<Overlay3DList>& overlay3d_channel() noexcept;

}  // namespace gz::render
