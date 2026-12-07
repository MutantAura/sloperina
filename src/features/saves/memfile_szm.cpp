#include "features/saves/memfile.hpp"

#include <cstring>

#include "core/binary.hpp"

namespace gz::features {

Result<usize, BinaryError> encode_szm(const MemfileSlot& slot, std::span<u8> out) noexcept {
  BinaryWriter w(out);
  if (auto r = w.write_le(kSzmMagic); !r) return Err(r.error());
  if (auto r = w.write_le(kSzmVersion); !r) return Err(r.error());
  if (auto r = w.write_le<u16>(slot.is_child ? 1u : 0u); !r) return Err(r.error());
  if (auto r = w.write_le(slot.pos); !r) return Err(r.error());
  if (auto r = w.write_le(slot.hp_cur); !r) return Err(r.error());
  if (auto r = w.write_le(slot.hp_max); !r) return Err(r.error());

  const u16 map_len = static_cast<u16>(slot.map.size());
  if (auto r = w.write_le(map_len); !r) return Err(r.error());
  if (map_len > 0) {
    if (auto r = w.write_bytes({reinterpret_cast<const u8*>(slot.map.c_str()), map_len}); !r)
      return Err(r.error());
  }

  const u32 blob_len = static_cast<u32>(slot.gd_blob_size);
  if (auto r = w.write_le(blob_len); !r) return Err(r.error());
  if (blob_len > 0 && slot.gd_blob) {
    if (auto r = w.write_bytes({slot.gd_blob, blob_len}); !r)
      return Err(r.error());
  }
  return w.pos();
}

Result<void, BinaryError> decode_szm(std::span<const u8> in, MemfileSlot& out_slot,
                                     FixedPool<4u << 20>& pool) noexcept {
  BinaryReader r(in);
  auto magic = r.read_le<u32>();
  auto ver = r.read_le<u16>();
  auto flags = r.read_le<u16>();
  if (!magic || *magic != kSzmMagic || !ver || *ver != kSzmVersion || !flags)
    return Err(BinaryError::EndOfBuffer);

  auto pos = r.read_le<Vec3>();
  auto hp_cur = r.read_le<i32>();
  auto hp_max = r.read_le<i32>();
  auto map_len = r.read_le<u16>();
  if (!pos || !hp_cur || !hp_max || !map_len || *map_len >= 64)
    return Err(BinaryError::EndOfBuffer);

  auto map_bytes = r.read_bytes(*map_len);
  if (!map_bytes)
    return Err(map_bytes.error());

  auto blob_len = r.read_le<u32>();
  if (!blob_len)
    return Err(blob_len.error());
  auto blob_bytes = r.read_bytes(*blob_len);
  if (!blob_bytes)
    return Err(blob_bytes.error());

  if (out_slot.gd_blob) {
    pool.free(out_slot.gd_blob);
    out_slot.gd_blob = nullptr;
    out_slot.gd_blob_size = 0;
  }

  if (*blob_len > 0) {
    auto* mem = static_cast<u8*>(pool.alloc(*blob_len));
    if (!mem)
      return Err(BinaryError::Overflow);
    std::memcpy(mem, blob_bytes->data(), *blob_len);
    out_slot.gd_blob = mem;
    out_slot.gd_blob_size = *blob_len;
  }

  out_slot.occupied = true;
  out_slot.is_child = (*flags & 1u) != 0;
  out_slot.pos = *pos;
  out_slot.hp_cur = *hp_cur;
  out_slot.hp_max = *hp_max;
  out_slot.map.assign(
      std::string_view(reinterpret_cast<const char*>(map_bytes->data()), map_bytes->size()));
  return {};
}

}  // namespace gz::features
