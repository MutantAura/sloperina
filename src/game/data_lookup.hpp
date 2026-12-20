#pragma once

#include <span>
#include <string_view>

#include "game/generated/data.h"

namespace gz::game::data {

inline const warp_map_t* find_warp_map(std::string_view name) noexcept {
  for (int i = 0; i < data_n_warp_maps; ++i) {
    if (static_cast<std::string_view>(data_warp_maps[i].name) == name)
      return &data_warp_maps[i];
  }
  return nullptr;
}

inline const spawn_t* find_spawn(const warp_map_t& map, std::string_view pos) noexcept {
  for (int i = 0; i < map.n; ++i) {
    const spawn_t& s = data_spawns[map.first + i];
    if (static_cast<std::string_view>(s.pos) == pos)
      return &s;
  }
  return nullptr;
}

template <typename T>
inline const T* find_by_map(std::span<const T> maps, std::string_view name) noexcept {
  for (const T& m : maps) {
    if (static_cast<std::string_view>(m.map) == name)
      return &m;
  }
  return nullptr;
}

}  // namespace gz::game::data
