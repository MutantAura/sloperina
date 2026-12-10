#pragma once

#include <optional>
#include <string_view>

#include "core/string.hpp"

// Remote commands for finding where the game keeps things.
namespace gz::app::remote {

// actor <name>, attention, findref <hex>, peek <hex> [bytes], nohit <owner hex> <0|1> and
// guardbits <name>, hudtest <hex target> <hex cmd> <n> | off, and rtbinds. nullopt for any other verb; otherwise whether it worked.
std::optional<bool> run_debug_command(std::string_view verb, std::string_view args,
                                      StringSink& out) noexcept;

}  // namespace gz::app::remote
