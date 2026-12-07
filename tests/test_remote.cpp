#include <cassert>
#include <cstdio>

#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"
#include "fakes/fake_fs.hpp"
#include "features/link/cheats.hpp"

using namespace gz;
using namespace gz::app;

int main() {
  test::FakeFileSystem fs;
  core_settings().remote_control = true;
  menu_system().reset();

  // Write a multi-line remote script exercising core verbs + bolt-on feature routing.
  const std::string_view script =
      "status\n"
      "menu open\n"
      "cheat energy on\n"
      "cheat rupees on\n"
      "watch\n";
  assert(fs.write_file(kRemoteCmdPath,
                       {reinterpret_cast<const u8*>(script.data()), script.size()})
             .has_value());

  remote_controller().tick(fs);

  assert(menu_system().is_open());
  assert(features::cheats_feature().inf_energy);
  assert(features::cheats_feature().inf_rupees);

  const auto out = fs.read_text(kRemoteOutPath);
  assert(out.find("ok frames=") != std::string::npos);
  assert(out.find("menu=open") != std::string::npos);
  assert(out.find("cheat energy=on") != std::string::npos);
  assert(out.find("cheat rupees=on") != std::string::npos);
  assert(out.find("map=") != std::string::npos);

  // Command file should be consumed (deleted).
  u8 tmp[4]{};
  assert(!fs.read_file(kRemoteCmdPath, tmp).has_value());

  std::printf("test_remote: all checks passed\n");
  return 0;
}
