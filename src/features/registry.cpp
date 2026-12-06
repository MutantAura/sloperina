#include "app/feature.hpp"

namespace gz::app {

// Stage 3: empty registry; Stage 4 bolts on cheats, watches, and warp here.
std::span<Feature* const> feature_registry() noexcept { return {}; }

}  // namespace gz::app
