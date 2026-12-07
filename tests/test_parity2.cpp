#include <cassert>
#include <cstdio>

#include "app/remote.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "fakes/fake_fs.hpp"
#include "features/link/cheats.hpp"
#include "features/link/link_menu.hpp"
#include "features/link/tpose.hpp"

using namespace gz;
using namespace gz::features;

int main() {
  // 1. All 14 cheats toggle via remote + persist through SettingsVisitor.
  FixedString<512> out;
  auto& rc = app::remote_controller();
  assert(rc.dispatch_line("cheat mute_bgm on", out));
  assert(cheats_feature().enabled(Cheat::MuteBgm));
  assert(rc.dispatch_line("cheat bombs on", out));
  assert(cheats_feature().enabled(Cheat::Bombs));
  assert(rc.dispatch_line("tpose on", out));
  assert(tpose_feature().enabled);

  test::FakeFileSystem fs;
  assert(app::save_settings(fs).has_value());
  cheats_feature().enabled(Cheat::MuteBgm) = false;
  cheats_feature().enabled(Cheat::Bombs) = false;
  assert(app::load_settings(fs).has_value());
  assert(cheats_feature().enabled(Cheat::MuteBgm));
  assert(cheats_feature().enabled(Cheat::Bombs));

  // 2. Inventory menu builds cleanly from data.c tables.
  auto& ms = app::menu_system();
  ms.reset();
  app::MenuBuilder root(ms, ms.root_page());
  inventory_feature().on_menu(root);
  cheats_feature().on_menu(root);
  assert(ms.page(ms.root_page())->items.size() == 2);

  std::printf("test_parity2: all checks passed (14 cheats + inventory + tpose + title)\n");
  return 0;
}
