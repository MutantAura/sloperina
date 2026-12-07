#include <cassert>
#include <cstdio>
#include <cstring>

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/hash.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/warp.hpp"
#include "game/generated/actornames.h"
#include "game/generated/data.h"
#include "game/generated/flagnames.h"
#include "game/generated/memfilefields.h"

using namespace gz;

int main() {
  // Verify generated tables linked cleanly into C++23.
  assert(data_n_warp_maps > 50);
  assert(data_n_spawns > 100);
  assert(data_n_quests > 10);
  assert(data_n_items > 10);
  assert(actor_names_count > 100);
  assert(flagnames_count > 100);
  assert(memfilefields_count > 50);

  // Verify flagname lookup works.
  const char* fn = flagname(murmur3("Sequence_CurrentBanc"));
  assert(fn != nullptr && std::strcmp(fn, "Sequence_CurrentBanc") == 0);

  // Verify full warp + quest menu trees build without overflowing MenuSystem.
  auto& ms = app::menu_system();
  ms.reset();
  app::MenuBuilder root(ms, ms.root_page());
  features::warp_feature().on_menu(root);
  features::quests_feature().on_menu(root);
  assert(ms.page(ms.root_page())->items.size() == 2);

  std::printf("test_parity1: all checks passed (maps=%d spawns=%d quests=%d actors=%d)\n",
              data_n_warp_maps, data_n_spawns, data_n_quests, actor_names_count);
  return 0;
}
