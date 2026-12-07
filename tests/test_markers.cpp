#include <cassert>
#include <cstdio>

#include "fakes/fake_fs.hpp"
#include "features/views/airwall.hpp"
#include "features/views/markers.hpp"
#include "features/views/trail.hpp"
#include "game/generated/data.h"
#include "render/overlay3d.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  MarkersFeature mf;
  assert(mf.add_marker({10.0f, 20.0f, -30.0f}, "HyruleField", "spot1"));
  assert(mf.add_marker({1.0f, 2.0f, 3.0f}, "Market_Child", "spot2"));
  assert(mf.count() == 2);

  // Round-trip save & load in master-compatible CSV format via FakeFileSystem.
  test::FakeFileSystem fs;
  assert(mf.save_file(fs));
  mf.clear();
  assert(mf.count() == 0);
  assert(mf.load_file(fs));
  assert(mf.count() == 2);
  assert(mf.at(0).map == "HyruleField" && mf.at(0).name == "spot1");
  assert(mf.at(0).pos.x == 10.0f && mf.at(0).pos.y == 20.0f && mf.at(0).pos.z == -30.0f);

  // Malformed CSV lines are skipped without crashing.
  constexpr std::string_view kMixed =
      "# comment\n"
      "bad line\n"
      "2, 1.0, 2.0, 3.0, MapA, bad_shown\n"
      "1, 4.50, -2.25, 8.00, KokiriForest, good\n";
  assert(fs.write_file(kMarkersPath,
                       {reinterpret_cast<const u8*>(kMixed.data()), kMixed.size()})
             .has_value());
  assert(mf.load_file(fs));
  assert(mf.count() == 1);
  assert(mf.at(0).name == "good" && mf.at(0).pos.x == 4.5f && mf.at(0).pos.y == -2.25f);

  // Emit 24-segment ring + 3-edge prism beam + label into Overlay3D.
  render::Overlay3DList list{};
  render::Overlay3D ov(list);
  mf.on_overlay(ov);
  assert(ov.line_count() == 27);  // 24 ring + 3 prism beam edges
  assert(ov.label_count() == 1);

  // TrailFeature emission + bounce disc detection.
  TrailFeature tf;
  tf.shown = true;
  tf.record_sample({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f});
  tf.record_sample({1.0f, 2.0f, 3.0f}, {0.0f, 1.0f, 0.0f});
  tf.record_sample({4.0f, 5.0f, 6.0f}, {0.0f, 25.0f, 0.0f});  // |dv| >= 20 -> bounce ring
  tf.on_overlay(ov);
  assert(ov.line_count() == 27 + 2 + 12);  // +2 trail segments + 12-seg bounce ring

  // AirwallFeature penetration query on a real map from data_airmaps.
  AirwallFeature aw;
  auto q = aw.query_at(data_airmaps[0].map, {0.0f, 0.0f, 0.0f});
  assert(q.has_value());

  std::printf("test_markers: all checks passed\n");
  return 0;
}
