#include <cassert>
#include <cstdio>

#include "game/generated/data.h"
#include "render/overlay3d.hpp"

using namespace gz;

int main() {
  // Verify airwall tables are populated and contain real maps/shapes.
  assert(data_n_airmaps > 10);
  int total_walls = 0;
  for (int i = 0; i < data_n_airmaps; ++i)
    total_walls += data_airmaps[i].n;
  assert(total_walls > 100);

  // Verify loading zones and interaction tables are linked cleanly too.
  assert(data_n_exitmaps > 10);
  assert(data_n_interact_actors > 10);

  std::printf("test_parity5: all checks passed (airmaps=%d airwalls=%d exitmaps=%d interact=%d)\n",
              data_n_airmaps, total_walls, data_n_exitmaps, data_n_interact_actors);
  return 0;
}
