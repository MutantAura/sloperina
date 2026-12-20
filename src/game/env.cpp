#include "game/env.hpp"

namespace gz::game {

namespace {

constinit GameEnv g_active_env{};

constexpr u32 kSceneCurrentOff = 0x1F0;
constexpr u32 kSceneCountOff = 0x50;
constexpr u32 kSceneComponentsOff = 0x58;
constexpr u32 kSceneComponentsMax = 64;

}  // namespace

GameEnv& active_env() noexcept { return g_active_env; }

void set_active_env(GameEnv env) noexcept { g_active_env = env; }

uptr current_scene(const GameEnv& env) noexcept {
  if (!env)
    return 0;
  return env.follow_main(env.build->scene_mgr_ptr, {0, kSceneCurrentOff}).value_or(0);
}

std::optional<SceneComponents> scene_components(const GameEnv& env) noexcept {
  const uptr scene = current_scene(env);
  if (!scene)
    return std::nullopt;
  return scene_components(env, scene);
}

std::optional<SceneComponents> scene_components(const GameEnv& env, uptr scene) noexcept {
  const auto count = env.read_opt<u32>(scene + kSceneCountOff);
  const auto table = env.follow(scene, {kSceneComponentsOff});
  if (!count || !table || *count > kSceneComponentsMax || !aligned_ptr(*table))
    return std::nullopt;
  return SceneComponents{.scene = scene, .table = *table, .count = *count};
}

uptr SceneComponents::at(const GameEnv& env, u32 index) const noexcept {
  if (index >= count)
    return 0;
  auto comp = env.mem->read_ptr(table + index * sizeof(uptr));
  return (comp && aligned_ptr(*comp)) ? *comp : 0;
}

std::optional<SceneComponents::Found> SceneComponents::find(const GameEnv& env, u32 vt_off,
                                                            std::optional<u32> hint) const noexcept {
  if (vt_off == 0)
    return std::nullopt;
  if (hint) {
    if (const uptr c = at(env, *hint); env.has_vtable(c, vt_off))
      return Found{*hint, c};
  }
  for (u32 i = 0; i < count; ++i) {
    if (const uptr c = at(env, i); i != hint && env.has_vtable(c, vt_off))
      return Found{i, c};
  }
  return std::nullopt;
}

}  // namespace gz::game
