#pragma once

#include <optional>
#include <span>

#include "core/types.hpp"

namespace gz::render {

struct ShaderStageBlob {
  std::span<const u8> control{};
  std::span<const u8> code{};
};

struct BnshShaderInfo {
  u32 version = 0;
  u32 variation_count = 0;
  usize control_offset = 0;
  usize code_offset = 0;
};

// Parses the header of a Nintendo Switch BNSH binary shader container (used by Layout2 MergeShader).
std::optional<BnshShaderInfo> parse_bnsh_header(std::span<const u8> data) noexcept;

}  // namespace gz::render
