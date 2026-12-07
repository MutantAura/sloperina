#include "app/feature.hpp"

#include <array>

#include "features/link/cheats.hpp"
#include "features/scene/warp.hpp"
#include "features/views/watches.hpp"

namespace gz::app {

// Single central bolt-on feature registry (zero .init_array, zero heap allocation).
std::span<Feature* const> feature_registry() noexcept {
  static constinit std::array<Feature*, 3> list{};
  static constinit bool init = false;
  if (!init) {
    list[0] = &features::cheats_feature();
    list[1] = &features::watches_feature();
    list[2] = &features::warp_feature();
    init = true;
  }
  return list;
}

}  // namespace gz::app
