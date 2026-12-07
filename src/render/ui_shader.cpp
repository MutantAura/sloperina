#include "render/ui_shader.hpp"

#include "core/binary.hpp"

namespace gz::render {

std::optional<BnshShaderInfo> parse_bnsh_header(std::span<const u8> data) noexcept {
  // BNSH header: "BNSH" (4) + pad (4) + version (4) + bom (2) + alignment (1) + target_addr (1)
  // + name_off (4) + flags (2) + block_off (2) + reloc_off (4) + file_size (4) ...
  if (data.size() < 0x40)
    return std::nullopt;
  if (data[0] != 'B' || data[1] != 'N' || data[2] != 'S' || data[3] != 'H')
    return std::nullopt;

  BinaryReader r(data);
  if (!r.skip(8))
    return std::nullopt;
  auto ver = r.read_le<u32>();
  if (!ver.has_value())
    return std::nullopt;

  // Locate the embedded GRSC (shader container) magic if present.
  BnshShaderInfo info{};
  info.version = *ver;
  for (usize off = 0x20; off + 0x20 <= data.size(); off += 4) {
    if (data[off] == 'G' && data[off + 1] == 'R' && data[off + 2] == 'S' &&
        data[off + 3] == 'C') {
      BinaryReader gr(data.subspan(off));
      if (gr.skip(0x10)) {
        if (auto vc = gr.read_le<u32>(); vc.has_value())
          info.variation_count = *vc;
      }
      info.control_offset = off;
      return info;
    }
  }
  return info;
}

}  // namespace gz::render
