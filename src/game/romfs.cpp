#include "game/romfs.hpp"

#include "core/binary.hpp"
#include "core/string.hpp"
#include "platform/libc_imports.hpp"
#include "platform/nn_sdk.hpp"

namespace gz::game {

namespace {
constexpr usize kFileAlign = 16;
constexpr usize kMaxRomfsFile = 64u << 20;
constexpr int kFsRead = 1;
}  // namespace

std::span<const u8> sarc_find_member(std::span<const u8> sarc, std::string_view name) noexcept {
  if (sarc.size() < 0x20)
    return {};
  BinaryReader r(sarc);
  auto magic = r.read_le<u32>();
  auto hdr_len = r.read_le<u16>();
  auto bom = r.read_le<u16>();
  auto file_size = r.read_le<u32>();
  auto data_off = r.read_le<u32>();
  if (!magic || *magic != 0x43524153u || !bom || *bom != 0xFEFFu || !hdr_len || !file_size ||
      !data_off || *data_off > sarc.size()) {
    return {};
  }

  const usize sfat_off = *hdr_len;
  if (sfat_off + 0x0C > sarc.size())
    return {};
  BinaryReader sfat(sarc.subspan(sfat_off));
  auto sfat_magic = sfat.read_le<u32>();
  auto sfat_hdr = sfat.read_le<u16>();
  auto node_count = sfat.read_le<u16>();
  (void)sfat.skip(4);  // hash key
  if (!sfat_magic || *sfat_magic != 0x54414653u || !sfat_hdr || !node_count)
    return {};

  const usize nodes_off = sfat_off + *sfat_hdr;
  const usize sfnt_off = nodes_off + static_cast<usize>(*node_count) * 0x10u;
  if (sfnt_off + 8 > sarc.size())
    return {};
  const usize names_base = sfnt_off + 8u;

  for (u16 i = 0; i < *node_count; ++i) {
    BinaryReader nr(sarc.subspan(nodes_off + static_cast<usize>(i) * 0x10u, 0x10));
    (void)nr.skip(4);  // name hash
    auto attrs = nr.read_le<u32>();
    auto start = nr.read_le<u32>();
    auto end = nr.read_le<u32>();
    if (!attrs || !start || !end || *end < *start)
      continue;
    const usize name_off = names_base + static_cast<usize>(*attrs & 0xFFFFu) * 4u;
    if (name_off >= sarc.size())
      continue;
    usize nlen = 0;
    while (name_off + nlen < sarc.size() && sarc[name_off + nlen] != 0)
      ++nlen;
    const std::string_view entry_name(reinterpret_cast<const char*>(sarc.data() + name_off), nlen);
    if (entry_name == name) {
      const usize abs_start = *data_off + *start;
      const usize len = *end - *start;
      if (abs_start + len <= sarc.size())
        return sarc.subspan(abs_start, len);
      return {};
    }
  }
  return {};
}

u8* romfs_read(std::string_view path, usize* out_size) noexcept {
  FixedString<0x301> cpath(path);
  nn::fs::FileHandle fh{};
  if (nn::fs::OpenFile(&fh, cpath.c_str(), kFsRead) != 0)
    return nullptr;

  long size = 0;
  u8* data = nullptr;
  if (nn::fs::GetFileSize(&size, fh) == 0 && size > 0 && static_cast<usize>(size) <= kMaxRomfsFile) {
    const usize rounded = (static_cast<usize>(size) + kFileAlign - 1u) & ~(kFileAlign - 1u);
    data = static_cast<u8*>(aligned_alloc(kFileAlign, rounded));
    unsigned long got = 0;
    if (data && (nn::fs::ReadFile(&got, fh, 0, data, static_cast<unsigned long>(size)) != 0 ||
                 got != static_cast<unsigned long>(size))) {
      free(data);
      data = nullptr;
    }
  }
  nn::fs::CloseFile(fh);
  if (data && out_size)
    *out_size = static_cast<usize>(size);
  return data;
}

}  // namespace gz::game
