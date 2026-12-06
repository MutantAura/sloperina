#include <cassert>
#include <cstdio>
#include <cstring>

#include "fakes/fake_fs.hpp"
#include "platform/fs.hpp"

using namespace gz;
using namespace gz::platform;

int main() {
  char out[0x301];
  assert(validate_private_sd_path("sd:/sloperinaGZ/settings.ini", out));
  assert(std::strcmp(out, "/sloperinaGZ/settings.ini") == 0);
  assert(validate_private_sd_path("sd:/ootgz/settings.ini", out));
  assert(!validate_private_sd_path("sd:/atmosphere/config.ini", out));
  assert(!validate_private_sd_path("sd:/sloperinaGZ/../secret", out));
  assert(!validate_private_sd_path("sd:/sloperinaGZ//settings.ini", out));
  assert(!validate_private_sd_path("sd:/sloperinaGZ\\settings.ini", out));
  assert(!validate_private_sd_path("content:/Pack/Actor.pack", out));

  test::FakeFileSystem fs;
  assert(fs.mount() && fs.is_mounted());
  const u8 payload[4] = {1, 2, 3, 4};
  assert(fs.write_file("sd:/sloperinaGZ/test.bin", payload).has_value());
  u8 got[8]{};
  auto n = fs.read_file("sd:/sloperinaGZ/test.bin", got);
  assert(n.has_value() && *n == 4 && got[3] == 4);
  assert(fs.delete_file("sd:/sloperinaGZ/test.bin").has_value());
  assert(!fs.read_file("sd:/sloperinaGZ/test.bin", got).has_value());

  std::printf("test_sdfs: all checks passed\n");
  return 0;
}
