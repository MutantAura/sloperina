#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

#include "game/astc.hpp"
#include "render/cpu_ui.hpp"
#include "render/nvn_types.hpp"
#include "render/overlay3d.hpp"

using namespace gz;
using namespace gz::render;

int main() {
  // 1. Supported swapchain formats vs unsupported formats.
  assert(nvn_format_bpp(kNvnFmtRgba8) == 4);
  assert(nvn_format_bpp(kNvnFmtRgba8Srgb) == 4);
  assert(nvn_format_bpp(kNvnFmtRgbx8Srgb) == 4);
  assert(nvn_format_bpp(kNvnFmtRgb10A2) == 4);
  assert(nvn_format_bpp(kNvnFmtRgba16F) == 8);
  assert(nvn_format_bpp(0) == 0);
  assert(nvn_format_bpp(12345) == 0);

  // 2. Overlay3D batching & projection.
  Overlay3DList list{};
  Overlay3D ov(list);
  ov.box({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}, 0xFF00FF00u);
  assert(ov.line_count() == 12);
  ov.ring({0.0f, 0.0f, 0.0f}, 5.0f, 16, 0xFFFF00FFu);
  assert(ov.line_count() == 28);
  ov.beam({1.0f, 2.0f, 3.0f}, 2.0f, 10.0f, 0xFFFF00FFu);
  assert(ov.line_count() == 45);
  ov.label({0.0f, 0.0f, 0.0f}, "marker", 0xFFFFFFFFu);
  assert(ov.label_count() == 1);

  Mat44 identity{};
  auto p = project_world_point(identity, {0.0f, 0.0f, 0.0f}, 1280, 720);
  assert(p.has_value() && p->x == 640.0f && p->y == 360.0f);
  // Behind camera (w <= 0) rejected.
  Mat44 neg_w{};
  neg_w.m[3][3] = -1.0f;
  assert(!project_world_point(neg_w, {0.0f, 0.0f, 0.0f}, 1280, 720).has_value());

  // 3. ASTC void-extent block decode.
  std::array<u8, 16> blk{};
  blk[0] = 0xFC;
  blk[1] = 0x01;
  blk[9] = 0xAA;
  blk[11] = 0xBB;
  blk[13] = 0xCC;
  blk[15] = 0xFF;
  std::array<u8, 64> rgba{};
  assert(game::astc_decode_block_4x4(blk, rgba));
  assert(rgba[0] == 0xAA && rgba[1] == 0xBB && rgba[2] == 0xCC && rgba[3] == 0xFF);

  std::printf("test_render_format: all checks passed\n");
  return 0;
}
