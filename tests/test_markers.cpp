#include <cassert>
#include <cstdio>

#include "fakes/fake_fs.hpp"
#include "features/views/markers.hpp"
#include "features/views/world_views.hpp"
#include "render/overlay3d.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  MarkersFeature mf;
  assert(mf.add_marker({10.0f, 20.0f, -30.0f}, "HyruleField", "spot1"));
  assert(mf.add_marker({1.0f, 2.0f, 3.0f}, "Market_Child", "spot2"));
  assert(mf.count() == 2);

  // Round-trip save & load via FakeFileSystem.
  test::FakeFileSystem fs;
  assert(mf.save_file(fs));
  mf.clear();
  assert(mf.count() == 0);
  assert(mf.load_file(fs));
  assert(mf.count() == 2);
  assert(mf.at(0).map == "HyruleField" && mf.at(0).name == "spot1");
  assert(mf.at(0).pos.x == 10.0f && mf.at(0).pos.y == 20.0f && mf.at(0).pos.z == -30.0f);

  // Emit beams + labels into Overlay3D.
  render::Overlay3DList list{};
  render::Overlay3D ov(list);
  mf.on_overlay(ov);
  assert(ov.line_count() == 34);  // 2 markers * (16 ring + 1 beam)
  assert(ov.label_count() == 2);

  // WorldViewsFeature trail emission.
  WorldViewsFeature wv;
  wv.cucco_trail = true;
  wv.record_trail_sample({0.0f, 0.0f, 0.0f});
  wv.record_trail_sample({1.0f, 2.0f, 3.0f});
  wv.record_trail_sample({4.0f, 5.0f, 6.0f});
  wv.on_overlay(ov);
  assert(ov.line_count() == 36);  // +2 trail segments

  std::printf("test_markers: all checks passed\n");
  return 0;
}
