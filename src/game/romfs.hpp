#pragma once

#include <span>
#include <string_view>

#include "core/types.hpp"

namespace gz::game {

// Finds a named member inside a little-endian SARC archive (pure, host-testable).
std::span<const u8> sarc_find_member(std::span<const u8> sarc, std::string_view name) noexcept;

// Reads a file from the game's mounted RomFS ("content:/...") into a 16-byte-aligned buffer.
// Caller owns the returned pointer and must release it via `free()`.
// TODO(PORT_TODO PT-17): Return move-only RAII GameBuf instead of raw owning u8* from romfs_read/romfs_read_zs.
u8* romfs_read(std::string_view path, usize* out_size) noexcept;

// Reads and Zstd-decompresses a ".zs" RomFS file (automatically loading ZsDic.pack.zs's zs.zsdic
// when the frame references a dictionary). Caller owns the returned buffer (`free()`).
u8* romfs_read_zs(std::string_view path, usize* out_size) noexcept;

}  // namespace gz::game
