#pragma once

#include <span>

#include "core/alloc.hpp"
#include "core/types.hpp"

namespace gz::game {

// Decompresses a Zstandard frame (optionally using a raw dictionary) into a move-only
// 16-byte-aligned GameBuf. Returns an empty GameBuf on error.
GameBuf zstd_decompress(std::span<const u8> src, std::span<const u8> dict = {}) noexcept;

}  // namespace gz::game
