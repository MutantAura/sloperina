#pragma once

#include <span>

#include "core/types.hpp"

namespace gz::game {

// Decompresses a Zstandard frame (optionally using a raw dictionary) into a newly allocated
// 16-byte-aligned buffer (caller must free via `free()`). Returns nullptr on error.
// TODO(PORT_TODO PT-17): Return move-only RAII GameBuf instead of raw owning u8*.
u8* zstd_decompress(std::span<const u8> src, usize* out_size,
                    std::span<const u8> dict = {}) noexcept;

}  // namespace gz::game
