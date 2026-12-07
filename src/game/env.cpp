#include "game/env.hpp"

namespace gz::game {

namespace {
constinit GameEnv g_active_env{};
}

GameEnv& active_env() noexcept { return g_active_env; }

void set_active_env(GameEnv env) noexcept { g_active_env = env; }

}  // namespace gz::game
