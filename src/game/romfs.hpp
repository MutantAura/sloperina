#pragma once

#include <span>
#include <string_view>

#include "core/types.hpp"

namespace gz::game {

// Finds a named member inside a little-endian SARC archive (pure, host-testable).
std::span<const u8> sarc_find_member(std::span<const u8> sarc, std::string_view name) noexcept;

// Reads a file from the game's mounted RomFS ("content:/...") into a 16-byte-aligned buffer.
// Caller owns the returned pointer and must release it via `free()`.
u8* romfs_read(std::string_view path, usize* out_size) noexcept;

}  // namespace gz::game
