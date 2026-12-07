#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

#include "fakes/fake_fs.hpp"
#include "features/saves/memfile.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  static MemfileFeature mf;
  mf.pool().reset();
  const usize initial_free = mf.pool().free_bytes();

  // Populate a synthetic slot with a binary GameData blob and encode/decode .szm.
  MemfileSlot src{};
  src.occupied = true;
  src.map.assign("Market_Child");
  src.pos = {12.5f, 34.0f, -56.25f};
  src.hp_cur = 60;
  src.hp_max = 80;
  src.is_child = true;
  std::array<u8, 64> blob{};
  for (usize i = 0; i < blob.size(); ++i)
    blob[i] = static_cast<u8>(i * 3 + 1);
  src.gd_blob = blob.data();
  src.gd_blob_size = blob.size();

  std::vector<u8> encoded(4096, 0);
  auto sz = encode_szm(src, encoded);
  assert(sz.has_value() && *sz > 64);

  MemfileSlot dst{};
  assert(decode_szm({encoded.data(), *sz}, dst, mf.pool()).has_value());
  assert(dst.occupied);
  assert(dst.map == "Market_Child");
  assert(dst.pos.x == 12.5f && dst.pos.y == 34.0f && dst.pos.z == -56.25f);
  assert(dst.hp_cur == 60 && dst.hp_max == 80 && dst.is_child);
  assert(dst.gd_blob != nullptr && dst.gd_blob_size == blob.size());
  assert(std::memcmp(dst.gd_blob, blob.data(), blob.size()) == 0);

  // Truncated / bad-magic buffer rejected cleanly.
  assert(!decode_szm({encoded.data(), 4}, dst, mf.pool()).has_value());
  encoded[0] ^= 0xFF;
  assert(!decode_szm({encoded.data(), *sz}, dst, mf.pool()).has_value());

  // Freeing returns pool to full capacity.
  mf.pool().free(dst.gd_blob);
  assert(mf.pool().free_bytes() == initial_free);

  // Export/import round-trip through FakeFileSystem.
  encoded[0] ^= 0xFF;  // restore magic
  test::FakeFileSystem fs;
  assert(fs.write_file("sd:/sloperinaGZ/slot0.szm", {encoded.data(), *sz}).has_value());
  assert(mf.import_slot(0, fs, "sd:/sloperinaGZ/slot0.szm"));
  assert(mf.slot(0).occupied && mf.slot(0).map == "Market_Child");
  assert(mf.export_slot(0, fs, "sd:/sloperinaGZ/slot0_copy.szm"));
  assert(mf.import_slot(1, fs, "sd:/sloperinaGZ/slot0_copy.szm"));
  assert(mf.slot(1).occupied && mf.slot(1).hp_cur == 60);
  mf.clear_slot(0);
  mf.clear_slot(1);
  assert(mf.pool().free_bytes() == initial_free);

  std::printf("test_memfile: all checks passed\n");
  return 0;
}
