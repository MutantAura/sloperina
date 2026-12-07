/* The actors debug > actors > spawn by name offers (actornames.c, made by tools/actornames.py). */
#ifndef ACTORNAMES_H
#define ACTORNAMES_H

#ifdef __cplusplus
extern "C" {
#endif

extern const char *const actor_names[]; /* sorted */
extern const int actor_names_count;

#ifdef __cplusplus
}

#include <span>

namespace gz::game::data {
inline std::span<const char* const> actor_names_span() noexcept {
  return {actor_names, static_cast<std::size_t>(actor_names_count)};
}
}  // namespace gz::game::data
#endif

#endif
