#pragma once

#include <type_traits>
#include <utility>

#include "core/types.hpp"
#include "game/build_info.hpp"
#include "platform/memory.hpp"

namespace gz::game {

// Checked, typed call into a game function at (main_base + offset).
template <typename Sig, typename... Args>
  requires std::is_function_v<Sig>
auto call_game(uptr main_base, u32 offset, Args&&... args) noexcept {
  return reinterpret_cast<Sig*>(main_base + offset)(std::forward<Args>(args)...);
}

// Layer 2 execution environment: decouples src/game/ from Layer 4 (app/runtime.hpp)
// so game facades can run against either SafeMem on Switch 2 or FakeMemory in host tests.
struct GameEnv {
  platform::IMemory* mem = nullptr;
  uptr main_base = 0;
  const BuildOffsets* build = nullptr;

  constexpr bool valid() const noexcept {
    return mem != nullptr && main_base != 0 && build != nullptr;
  }
  constexpr explicit operator bool() const noexcept { return valid(); }

  template <typename T = void>
  constexpr platform::GamePtr<T> ptr(uptr addr) const noexcept {
    if (!mem)
      return {};
    return platform::GamePtr<T>(mem, addr);
  }

  template <typename T = void>
  constexpr platform::GamePtr<T> main_ptr(u32 offset) const noexcept {
    if (!valid() || offset == 0)
      return {};
    return platform::GamePtr<T>(mem, main_base + offset);
  }
};

GameEnv& active_env() noexcept;
void set_active_env(GameEnv env) noexcept;

}  // namespace gz::game
