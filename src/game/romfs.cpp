#include "game/romfs.hpp"

#include <array>

#include "core/binary.hpp"
#include "core/string.hpp"
#include "game/zstd.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/nn_sdk.hpp"

namespace gz::game {

namespace {
constexpr usize kFileAlign = 16;
constexpr usize kMaxRomfsFile = 64u << 20;
constexpr int kFsRead = 1;
}  // namespace

std::span<const u8> sarc_find_member(std::span<const u8> sarc, std::string_view name) noexcept {
  if (sarc.size() < 0x20 || load_le<u32>(sarc.data()) != 0x43524153u ||
      load_le<u16>(sarc.data() + 6) != 0xFEFFu) {
    return {};
  }
  const usize hdr_len = load_le<u16>(sarc.data() + 4);
  const u32 file_size = load_le<u32>(sarc.data() + 8);
  const u32 data_off = load_le<u32>(sarc.data() + 12);
  if (!hdr_len || !file_size || !data_off || data_off > sarc.size() || hdr_len + 0x0C > sarc.size())
    return {};

  const u8* sfat = sarc.data() + hdr_len;
  const usize sfat_hdr = load_le<u16>(sfat + 4);
  const u16 node_count = load_le<u16>(sfat + 6);
  if (load_le<u32>(sfat) != 0x54414653u || !sfat_hdr || !node_count)
    return {};

  const usize nodes_off = hdr_len + sfat_hdr;
  const usize names_base = nodes_off + static_cast<usize>(node_count) * 0x10u + 8u;
  if (names_base > sarc.size())
    return {};

  for (u16 i = 0; i < node_count; ++i) {
    const u8* node = sarc.data() + nodes_off + static_cast<usize>(i) * 0x10u;
    const u32 attrs = load_le<u32>(node + 4);
    const u32 start = load_le<u32>(node + 8);
    const u32 end = load_le<u32>(node + 12);
    const usize name_off = names_base + static_cast<usize>(attrs & 0xFFFFu) * 4u;
    if (end < start || name_off >= sarc.size())
      continue;
    const std::string_view entry_name =
        cstr_view(reinterpret_cast<const char*>(sarc.data() + name_off), sarc.size() - name_off);
    if (entry_name == name) {
      const usize abs_start = static_cast<usize>(data_off) + start;
      const usize len = end - start;
      return (abs_start + len <= sarc.size()) ? sarc.subspan(abs_start, len) : std::span<const u8>{};
    }
  }
  return {};
}

GameBuf romfs_read(std::string_view path) noexcept {
  RomFile f = RomFile::open(path);
  const i64 size = f.size();
  if (!f || size <= 0 || static_cast<usize>(size) > kMaxRomfsFile)
    return {};
  GameBuf data = GameBuf::alloc(static_cast<usize>(size), kFileAlign);
  if (!data || f.read_at(0, data.span()) != static_cast<usize>(size))
    return {};
  return data;
}

namespace {

constexpr std::string_view kZsDicPath = "content:/Pack/ZsDic.pack.zs";
constexpr usize kMaxDicts = 8;
constexpr u32 kDictMagic = 0xEC30A437u;  // the zstd dictionary magic

struct LoadedDict {
  u32 id = 0;
  ZstdDict dict{};
};

// The game's dictionaries: one is loaded the first time a frame asks for its ID, and kept until
// romfs_release (the fonts need only zs.zsdic, ID 1, and only at start-up).
constinit std::array<LoadedDict, kMaxDicts> g_dicts{};
constinit usize g_dict_count = 0;

const ZstdDict* load_dict(u32 id) noexcept {
  if (g_dict_count == kMaxDicts)
    return nullptr;
  GameBuf packed = romfs_read(kZsDicPath);
  if (!packed) {
    platform::log_printf("game files: can't read %.*s", static_cast<int>(kZsDicPath.size()),
                         kZsDicPath.data());
    return nullptr;
  }
  const char* why = nullptr;
  GameBuf sarc = zstd_decompress(packed.span(), nullptr, &why);
  packed = GameBuf{};
  if (!sarc) {
    platform::log_printf("game files: %.*s: %s", static_cast<int>(kZsDicPath.size()),
                         kZsDicPath.data(), why ? why : "error");
    return nullptr;
  }
  ZstdDict dict{};
  constexpr std::array<std::string_view, 4> kNames = {"zs.zsdic", "pack.zsdic", "bcett.byml.zsdic",
                                                       "bkprb.zsdic"};
  for (usize i = 0; i < kNames.size() && !dict; ++i) {
    const auto member = sarc_find_member(sarc.span(), kNames[i]);
    if (member.size() >= 8 && load_le<u32>(member.data()) == kDictMagic &&
        load_le<u32>(member.data() + 4) == id)
      dict = ZstdDict::load(member);  // it copies what it keeps
  }
  if (!dict) {
    platform::log_printf("game files: no zstd dictionary %u in %.*s", static_cast<unsigned>(id),
                         static_cast<int>(kZsDicPath.size()), kZsDicPath.data());
    return nullptr;
  }
  g_dicts[g_dict_count] = LoadedDict{id, std::move(dict)};
  return &g_dicts[g_dict_count++].dict;
}

const ZstdDict* dict_for(u32 id) noexcept {
  for (const LoadedDict& d : std::span(g_dicts).first(g_dict_count)) {
    if (d.id == id)
      return &d.dict;
  }
  return load_dict(id);
}

}  // namespace

void romfs_release() noexcept {
  while (g_dict_count)
    g_dicts[--g_dict_count] = LoadedDict{};
}

GameBuf romfs_read_zs(std::string_view path) noexcept {
  GameBuf packed = romfs_read(path);
  if (!packed) {
    platform::log_printf("game files: can't read %.*s", static_cast<int>(path.size()), path.data());
    return {};
  }
  const char* why = nullptr;
  GameBuf out{};
  const u32 id = zstd_frame_dict_id(packed.span());
  const ZstdDict* dict = nullptr;
  if (id && (dict = dict_for(id)) == nullptr)
    why = "its zstd dictionary didn't load";
  else
    out = zstd_decompress(packed.span(), dict, &why);
  if (!out)
    platform::log_printf("game files: %.*s: %s", static_cast<int>(path.size()), path.data(),
                         why ? why : "error");
  return out;
}

RomFile RomFile::open(std::string_view path) noexcept {
  FixedString<0x301> cpath(path);
  nn::fs::FileHandle fh{};
  RomFile f;
  if (nn::fs::OpenFile(&fh, cpath.c_str(), kFsRead) == 0) {
    f.handle_ = fh.handle;
    f.open_ = true;
  }
  return f;
}

i64 RomFile::size() const noexcept {
  long size = 0;
  if (!open_ || nn::fs::GetFileSize(&size, nn::fs::FileHandle{handle_}) != 0)
    return -1;
  return static_cast<i64>(size);
}

usize RomFile::read_at(u64 at, std::span<u8> out) const noexcept {
  unsigned long got = 0;
  if (!open_ || nn::fs::ReadFile(&got, nn::fs::FileHandle{handle_}, static_cast<long>(at), out.data(),
                                 static_cast<unsigned long>(out.size())) != 0)
    return 0;
  return static_cast<usize>(got);
}

void RomFile::close() noexcept {
  if (open_)
    nn::fs::CloseFile(nn::fs::FileHandle{handle_});
  open_ = false;
}

}  // namespace gz::game
