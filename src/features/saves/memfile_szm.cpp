#include "features/saves/memfile.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <type_traits>

#include "core/binary.hpp"
#include "features/saves/memfile_internal.hpp"

namespace gz::features {

namespace {

struct SzmHeader {
  char magic[4];
  u16 format;
  u16 header_size;
  u32 body_size;
  u32 body_crc;
  i8 child;
  u8 pad[3];
  char game[16];
  char sloperina[32];
  char map[kGdStrLen];
  char name[32];
};
static_assert(sizeof(SzmHeader) == 164, "SzmHeader must match the .szm file's layout");
static_assert(sizeof(SzmHeader) == kSzmHeaderMin, "SzmHeader must match kSzmHeaderMin");

static_assert(sizeof(SessionStr) == szm::kStringRecordSize);
static_assert(offsetof(SessionStr, hash) == 0 && offsetof(SessionStr, val) == 4);

static_assert(sizeof(MemfileCucco) == szm::kCuccoRecordSize);
static_assert(offsetof(MemfileCucco, instance_id) == 0 && offsetof(MemfileCucco, name_hash) == 8 &&
              offsetof(MemfileCucco, flags) == 12 && offsetof(MemfileCucco, model_fade_active) == 13 &&
              offsetof(MemfileCucco, model_vis_flags) == 14 && offsetof(MemfileCucco, active_node) == 16 &&
              offsetof(MemfileCucco, home_pos) == 20 && offsetof(MemfileCucco, counter_val) == 32 &&
              offsetof(MemfileCucco, air_val) == 36 && offsetof(MemfileCucco, landing_water_count) == 40 &&
              offsetof(MemfileCucco, model_alpha) == 44 && offsetof(MemfileCucco, model_fade_step) == 48 &&
              offsetof(MemfileCucco, model_fade_flags) == 52 && offsetof(MemfileCucco, water_1d0) == 56 &&
              offsetof(MemfileCucco, water_190) == 58 && offsetof(MemfileCucco, water_depth) == 60);

void copy_padded_str(std::span<char> dst, std::string_view src) noexcept {
  if (dst.empty())
    return;
  const usize n = std::min(src.size(), dst.size() - 1);
  if (n > 0)
    std::memcpy(dst.data(), src.data(), n);
  std::memset(dst.data() + n, 0, dst.size() - n);
}

bool valid_instance_id(u64 id) noexcept {
  return id != 0 && id != ~u64{0} && id != 0xFFFFFFFFull;
}

// Helper for writing TLV sections and sized sub-blocks into a BinaryWriter.
struct SzmWriter {
  BinaryWriter w;
  u8* base = nullptr;
  bool ok = true;

  explicit SzmWriter(std::span<u8> buf) noexcept : w(buf), base(buf.data()) {}

  void write_raw(std::span<const u8> src) noexcept {
    if (!ok || src.empty())
      return;
    if (!w.write_bytes(src))
      ok = false;
  }

  template <typename... T>
  void write(const T&... v) noexcept {
    (write_raw(bytes_of(v)), ...);
  }

  usize begin_sized() noexcept {
    const usize size_at = w.pos();
    write(u32{0});
    return size_at;
  }

  usize begin_section(u32 tag) noexcept {
    write(tag);
    return begin_sized();
  }

  void end_sized(usize size_at) noexcept {
    if (!ok)
      return;
    const u32 len = static_cast<u32>(w.pos() - (size_at + 4u));
    store_le(base + size_at, len);
  }

  template <typename Fn>
  void sized(Fn&& fn) noexcept {
    const usize at = begin_sized();
    fn();
    end_sized(at);
  }

  template <typename Fn>
  void section(u32 tag, Fn&& fn) noexcept {
    const usize at = begin_section(tag);
    fn();
    end_sized(at);
  }

  void write_blob(std::span<const u8> src) noexcept {
    write(static_cast<u32>(src.size()));
    if (!src.empty() && src.data())
      write_raw(src);
  }
};

// Section-body reader: BinaryReader with bool-returning reads (the decoders chain them with ||).
struct SzmReader {
  BinaryReader r{std::span<const u8>{}};

  std::span<const u8> rest() const noexcept { return r.peek_rest(); }

  bool read_raw(std::span<u8> dst) noexcept {
    const auto bytes = r.read_bytes(dst.size());
    if (!bytes)
      return false;
    if (!dst.empty())
      std::memcpy(dst.data(), bytes->data(), dst.size());
    return true;
  }

  template <typename... T>
  bool read(T&... v) noexcept {
    return ([&](auto& d) noexcept {
      const auto x = r.read_le<std::remove_reference_t<decltype(d)>>();
      if (x)
        d = *x;
      return x.has_value();
    }(v) && ...);
  }

  bool read_sized(SzmReader& sub) noexcept {
    u32 len = 0;
    if (!read(len))
      return false;
    const auto bytes = r.read_bytes(len);
    if (!bytes)
      return false;
    sub = SzmReader{BinaryReader(*bytes)};
    return true;
  }

  bool read_blob(std::span<u8> dst) noexcept {
    SzmReader blob{};
    return read_sized(blob) && blob.read_raw(dst);
  }
};

template <typename T, typename ParseFn>
bool decode_records(const u8* p, u32 size, u32 min_record, u32 max_count, MemfileBuf& dst_buf,
                    u32& count_out, MemfilePool& pool, ParseFn&& parse, bool* truncated = nullptr) noexcept {
  if (size < 4u)
    return true;
  const u32 record = load_le<u32>(p);
  p += 4;
  u32 count = record >= min_record ? (size - 4u) / record : 0u;
  if (max_count && count > max_count) {
    count = max_count;
    if (truncated)
      *truncated = true;
  }
  if (count == 0)
    return true;
  dst_buf = MemfileBuf::alloc_array<T>(pool, count);
  if (!dst_buf)
    return false;
  auto* dst = dst_buf.as<T>();
  count_out = 0;
  for (u32 i = 0; i < count; ++i, p += record) {
    T e{};
    if (parse(p, record, e))
      dst[count_out++] = e;
  }
  return true;
}

bool decode_state(SzmReader& in, MemfileSlot& st) noexcept {
  std::array<char, kGdStrLen> start_buf{};
  u8 flags = 0;
  i32 child = -1;
  if (!in.read_raw(bytes_of(start_buf)) ||
      !in.read(st.x, st.y, st.z, st.fx, st.fz, flags, st.life, st.magic, st.nayru_left,
               st.nayru_total, st.time_sec, child)) {
    return false;
  }
  start_buf[kGdStrLen - 1] = '\0';
  st.start.assign(cstr_view(start_buf.data(), kGdStrLen));
  st.have_pos = (flags & szm::kStatePos) != 0;
  st.have_life = (flags & szm::kStateLife) != 0;
  st.have_magic = (flags & szm::kStateMagic) != 0;
  st.have_time = ((flags & szm::kStateTime) != 0) && st.time_sec < kDaySeconds;
  st.have_nayru = (flags & szm::kStateNayru) != 0;
  st.is_child = (child == 0 || child == 1) ? std::optional<bool>(child == 1) : std::nullopt;
  return true;
}

void decode_camera(SzmReader& in, MemfileSlot& st) noexcept {
  u8 cam = 0;
  u8 actions = 0;
  if (!in.read(cam) || !in.read_blob(st.camera) || !in.read_blob(st.comp_head) ||
      !in.read_blob(st.comp_turn) || !in.read(st.view, actions) || actions > kCameraActionsMax) {
    return;
  }
  for (u8 i = 0; i < actions; ++i) {
    SzmReader entry{};
    if (!in.read_sized(entry) || !entry.read(st.action_vtable[i], st.action_node_idx[i]) ||
        !entry.read_blob(st.action[i])) {
      return;
    }
  }
  st.camera_actions = static_cast<i32>(actions);
  st.have_camera = (cam & szm::kCamState) != 0;
  st.have_component = (cam & szm::kCamComponent) != 0;
}

bool decode_scalars(const u8* p, u32 size, MemfileSlot& st, MemfilePool& pool) noexcept {
  return decode_records<SessionScalar>(
      p, size, szm::kScalarRecordSize, 0, st.s_scalars, st.s_scalar_count, pool,
      [](const u8* r, u32, SessionScalar& e) noexcept {
        e.hash = load_le<u32>(r);
        e.kind = r[4];
        e.width = r[5];
        std::memcpy(e.val.data(), r + 6, e.val.size());
        return e.kind < std::to_underlying(SessionKind::Count) &&
               e.kind != std::to_underlying(SessionKind::Str) && e.width == kKindWidth[e.kind];
      });
}

bool decode_strings(const u8* p, u32 size, MemfileSlot& st, MemfilePool& pool) noexcept {
  return decode_records<SessionStr>(
      p, size, szm::kStringRecordSize, 0, st.s_strs, st.s_str_count, pool,
      [](const u8* r, u32, SessionStr& e) noexcept {
        std::memcpy(&e, r, sizeof(SessionStr));
        e.val[kGdStrLen - 1] = '\0';
        return true;
      });
}

bool decode_actors(const u8* p, u32 size, MemfileSlot& st, MemfilePool& pool) noexcept {
  if (size < 5u)
    return true;
  bool truncated = (p[0] & szm::kActorsTruncated) != 0;
  const bool ok = decode_records<MemfileActor>(
      p + 1, size - 1, szm::kActorRecordMin, static_cast<u32>(kMemfileActorsMax), st.actors,
      st.actor_count, pool,
      [](const u8* r, u32 record, MemfileActor& e) noexcept {
        e.instance_id = load_le<u64>(r);
        std::memcpy(e.pos.data(), r + 8, 12);
        std::memcpy(e.rot.data(), r + 20, 36);
        e.life = load_le<i32>(r + 56);
        e.max_life = load_le<i32>(r + 60);
        e.state = r[64];
        e.flags = r[65];
        if (record >= 70u)
          e.name_hash = load_le<u32>(r + 66);
        if (record >= szm::kActorRecordSize) {
          e.bb_off = load_le<u32>(r + 70);
          e.bb_len = load_le<u32>(r + 74);
        } else {
          e.flags &= static_cast<u8>(~kActorFBb);
        }
        return valid_instance_id(e.instance_id);
      },
      &truncated);
  if (!ok)
    return false;
  st.have_actors = true;
  st.actors_truncated = truncated;
  return true;
}

bool decode_cuccos(const u8* p, u32 size, MemfileSlot& st, MemfilePool& pool) noexcept {
  return decode_records<MemfileCucco>(
      p, size, szm::kCuccoRecordMin, static_cast<u32>(kMemfileCuccosMax), st.cuccos,
      st.cucco_count, pool, [](const u8* r, u32 record, MemfileCucco& c) noexcept {
        std::memcpy(&c, r, record >= szm::kCuccoRecordSize ? szm::kCuccoRecordSize : szm::kCuccoRecordMin);
        c.pad0 = 0;
        c.pad1 = 0;
        c.pad2 = 0;
        if (record < szm::kCuccoRecordSize)
          c.flags &= static_cast<u8>(~kCuccoFWater);
        return valid_instance_id(c.instance_id);
      });
}

bool decode_held(SzmReader& in, MemfileSlot& st, MemfilePool& pool) noexcept {
  MemfileHeld h{};
  SzmReader abb{};
  SzmReader aibb{};
  if (!in.read(h.flags, h.instance_id, h.name_hash) ||
      !in.read_raw(bytes_of(h.pack_name)) ||
      !in.read(h.pos, h.rot, h.life, h.max_life) || !in.read_sized(abb) || !in.read_sized(aibb)) {
    return true;
  }
  h.pack_name[kHeldNameLen - 1] = '\0';
  if (h.pack_name[0] == '\0' && h.instance_id == 0)
    return true;
  const auto abb_bytes = abb.rest(), aibb_bytes = aibb.rest();
  if (abb_bytes.size() > kHeldBbMax || aibb_bytes.size() > kHeldBbMax)
    return true;
  if (!alloc_copy_pool(pool, h.actor_bb, abb_bytes) || !alloc_copy_pool(pool, h.ai_bb, aibb_bytes))
    return false;
  if ((h.flags & kHeldFCucco) != 0) {
    h.cucco.instance_id = h.instance_id;
    h.cucco.name_hash = h.name_hash;
    h.cucco.active_node = 0xFFFFu;
    h.cucco.air_val = -1.0f;
    auto& c = h.cucco;
    if (!in.read(c.flags, c.model_fade_active, c.model_vis_flags, c.active_node, c.home_pos,
                 c.counter_val, c.air_val, c.landing_water_count, c.model_alpha, c.model_fade_step,
                 c.model_fade_flags)) {
      h.flags &= static_cast<u8>(~kHeldFCucco);
    } else if ((c.flags & kCuccoFWater) != 0 &&
               !in.read(c.water_1d0, c.water_190, c.water_depth)) {
      c.flags &= static_cast<u8>(~kCuccoFWater);
    }
  }
  h.valid = true;
  st.held = std::move(h);
  return true;
}

void decode_extra(SzmReader& in, MemfileSlot& st) noexcept {
  u8 xflags = 0;
  if (!in.read(xflags))
    return;
  if (in.read(st.vel) && (xflags & szm::kExtraVel) != 0)
    st.have_vel = true;
  if (in.read(st.fall) && (xflags & szm::kExtraFall) != 0)
    st.have_fall = true;
  if (in.read_raw(st.savepos_a) && in.read_raw(st.savepos_b) &&
      (xflags & szm::kExtraSavePos) != 0) {
    st.have_savepos = true;
  }
  if (in.read_raw(st.player_restart) && (xflags & szm::kExtraRestart) != 0) {
    st.have_restart = true;
  }
  if (in.read(st.rng) && (xflags & szm::kExtraRng) != 0 &&
      (st.rng[0] | st.rng[1] | st.rng[2] | st.rng[3]) != 0) {
    st.have_rng = true;
  }
  if (in.read(st.void_ring_hit, st.void_ring_point, st.void_ring_origin, st.void_ring_cell,
              st.void_ring_face, st.void_ring_phase) &&
      (xflags & szm::kExtraVoidRing) != 0) {
    st.void_ring_hit &= 1u;
    st.void_ring_phase %= 10u;
    if (!st.void_ring_hit ||
        (finite_coords(st.void_ring_point) && finite_coords(st.void_ring_origin))) {
      st.have_void_ring = true;
    }
  }
}

using HookSnap = game::HookshotRecordSnapshot;
static_assert(std::is_standard_layout_v<HookSnap>);

constexpr std::array<usize, 4> kHookBoolOffsets = {
    offsetof(HookSnap, tracked_storage),
    offsetof(HookSnap, have_hook),
    offsetof(HookSnap, bullet) + offsetof(game::HookshotBulletSnapshot, enabled),
    offsetof(HookSnap, bullet) + offsetof(game::HookshotBulletSnapshot, body_suppressed),
};

// The HOOK section: the snapshot version, its size and count, then each saved snapshot's bytes. A
// snapshot whose version, weapon or bools don't check out is skipped.
void decode_hookshot(SzmReader& in, MemfileSlot& st) noexcept {
  u32 version = 0;
  u32 size = 0;
  u8 count = 0;
  if (!in.read(version, size, count) || version != game::kHookshotSnapshotVersion || size != sizeof(HookSnap))
    return;
  for (u8 i = 0; i < count; ++i) {
    const auto raw = in.r.read_bytes(sizeof(HookSnap));
    if (!raw)
      return;
    const u8* p = raw->data();
    if (load_le<u32>(p + offsetof(HookSnap, version)) != game::kHookshotSnapshotVersion ||
        !std::ranges::all_of(kHookBoolOffsets, [p](usize off) noexcept { return p[off] <= 1u; })) {
      continue;
    }
    const u32 key = load_le<u32>(p + offsetof(HookSnap, key));
    for (usize w = 0; w < game::kHookshotWeapons.size(); ++w) {
      if (game::kHookshotWeapons[w].key == key && st.hookshot[w].version == 0)
        std::memcpy(&st.hookshot[w], p, sizeof(HookSnap));
    }
  }
}

void write_game_data(SzmWriter& o, const MemfileSlot& st) noexcept {
  o.section(szm::kGameData, [&] {
    if (st.save_buf && !st.save_buf.empty())
      o.write_raw(st.save_buf.span());
  });
}

void write_scalars(SzmWriter& o, const MemfileSlot& st) noexcept {
  o.section(szm::kScalars, [&] {
    o.write(szm::kScalarRecordSize);
    if (st.s_scalars && st.s_scalar_count > 0) {
      for (const SessionScalar& e : std::span(st.s_scalars.as<SessionScalar>(), st.s_scalar_count)) {
        o.write(e.hash, e.kind, e.width);
        o.write_raw(e.val);
      }
    }
  });
}

void write_strings(SzmWriter& o, const MemfileSlot& st) noexcept {
  o.section(szm::kStrings, [&] {
    o.write(szm::kStringRecordSize);
    if (st.s_strs && st.s_str_count > 0) {
      for (const SessionStr& e : std::span(st.s_strs.as<SessionStr>(), st.s_str_count))
        o.write_raw(bytes_of(e));
    }
  });
}

void write_state(SzmWriter& o, const MemfileSlot& st) noexcept {
  o.section(szm::kState, [&] {
    const u8 flags = (st.have_pos ? szm::kStatePos : 0u) | (st.have_life ? szm::kStateLife : 0u) |
                     (st.have_magic ? szm::kStateMagic : 0u) |
                     (st.have_time ? szm::kStateTime : 0u) |
                     (st.have_nayru ? szm::kStateNayru : 0u);
    std::array<char, kGdStrLen> start_buf{};
    copy_padded_str(start_buf, st.start.view());
    o.write_raw(bytes_of(start_buf));
    o.write(st.x, st.y, st.z, st.fx, st.fz, flags, st.life, st.magic, st.nayru_left,
            st.nayru_total, st.time_sec, szm_child(st));
  });
}

void write_camera(SzmWriter& o, const MemfileSlot& st) noexcept {
  o.section(szm::kCamera, [&] {
    const u8 cam =
        (st.have_camera ? szm::kCamState : 0u) | (st.have_component ? szm::kCamComponent : 0u);
    const u8 actions =
        static_cast<u8>(std::clamp(st.camera_actions, 0, static_cast<i32>(kCameraActionsMax)));
    o.write(cam);
    o.write_blob(st.camera);
    o.write_blob(st.comp_head);
    o.write_blob(st.comp_turn);
    o.write(st.view, actions);
    for (u8 i = 0; i < actions; ++i) {
      o.sized([&] {
        o.write(st.action_vtable[i], st.action_node_idx[i]);
        o.write_blob(st.action[i]);
      });
    }
  });
}

void write_actors(SzmWriter& o, const MemfileSlot& st) noexcept {
  if (!st.have_actors)
    return;
  o.section(szm::kActors, [&] {
    const u8 aflags = st.actors_truncated ? szm::kActorsTruncated : 0u;
    o.write(aflags, szm::kActorRecordSize);
    if (st.actors && st.actor_count > 0) {
      for (const MemfileActor& e : std::span(st.actors.as<MemfileActor>(), st.actor_count)) {
        o.write(e.instance_id, e.pos, e.rot, e.life, e.max_life, e.state, e.flags, e.name_hash,
                e.bb_off, e.bb_len);
      }
    }
  });
}

void write_actor_bb(SzmWriter& o, const MemfileSlot& st) noexcept {
  if (!(st.actor_bb && !st.actor_bb.empty()))
    return;
  o.section(szm::kActorBb, [&] { o.write_raw(st.actor_bb.span()); });
}

void write_cuccos(SzmWriter& o, const MemfileSlot& st) noexcept {
  if (!(st.cuccos && st.cucco_count > 0))
    return;
  o.section(szm::kCucco, [&] {
    o.write(szm::kCuccoRecordSize);
    for (MemfileCucco c : std::span(st.cuccos.as<MemfileCucco>(), st.cucco_count)) {
      c.pad0 = 0;
      c.pad1 = 0;
      c.pad2 = 0;
      o.write_raw(bytes_of(c));
    }
  });
}

void write_held(SzmWriter& o, const MemfileSlot& st) noexcept {
  if (!st.held.valid)
    return;
  const auto& h = st.held;
  o.section(szm::kHeld, [&] {
    o.write(h.flags, h.instance_id, h.name_hash);
    o.write_raw(bytes_of(h.pack_name));
    o.write(h.pos, h.rot, h.life, h.max_life);
    o.write_blob(h.actor_bb.span());
    o.write_blob(h.ai_bb.span());
    if ((h.flags & kHeldFCucco) != 0) {
      const auto& c = h.cucco;
      o.write(c.flags, c.model_fade_active, c.model_vis_flags, c.active_node, c.home_pos,
              c.counter_val, c.air_val, c.landing_water_count, c.model_alpha, c.model_fade_step,
              c.model_fade_flags);
      if ((c.flags & kCuccoFWater) != 0)
        o.write(c.water_1d0, c.water_190, c.water_depth);
    }
  });
}

void write_hookshot(SzmWriter& o, const MemfileSlot& st) noexcept {
  const auto saved = std::ranges::count_if(st.hookshot, [](const HookSnap& s) noexcept { return s.version != 0; });
  if (saved == 0)
    return;
  o.section(szm::kHookshot, [&] {
    o.write(game::kHookshotSnapshotVersion, static_cast<u32>(sizeof(HookSnap)), static_cast<u8>(saved));
    for (const HookSnap& s : st.hookshot) {
      if (s.version != 0)
        o.write_raw(bytes_of(s));
    }
  });
}

void write_extra(SzmWriter& o, const MemfileSlot& st) noexcept {
  if (!(st.have_vel || st.have_fall || st.have_savepos || st.have_restart || st.have_rng ||
        st.have_void_ring))
    return;
  o.section(szm::kExtra, [&] {
    const u8 xflags =
        (st.have_vel ? szm::kExtraVel : 0u) | (st.have_fall ? szm::kExtraFall : 0u) |
        (st.have_savepos ? szm::kExtraSavePos : 0u) |
        (st.have_restart ? szm::kExtraRestart : 0u) | (st.have_rng ? szm::kExtraRng : 0u) |
        (st.have_void_ring ? szm::kExtraVoidRing : 0u);
    o.write(xflags, st.vel, st.fall);
    o.write_raw(st.savepos_a);
    o.write_raw(st.savepos_b);
    o.write_raw(st.player_restart);
    o.write(st.rng, st.void_ring_hit, st.void_ring_point, st.void_ring_origin, st.void_ring_cell,
            st.void_ring_face, st.void_ring_phase);
  });
}

}  // namespace

std::string_view szm_error_message(SzmError err) noexcept {
  static constexpr std::array<std::string_view, 8> kMsgs = {{
      "that file isn't a memfile",
      "that memfile needs a newer sloperina",
      "that memfile was made by a test build of sloperina",
      "that memfile is for another version of the game",
      "that memfile is damaged",
      "that memfile's game data isn't readable",
      "not enough memory for that memfile",
      "memfile output buffer too small",
  }};
  const usize idx = std::to_underlying(err);
  return idx < kMsgs.size() ? kMsgs[idx] : kMsgs[std::to_underlying(SzmError::Damaged)];
}

u32 szm_crc32(std::span<const u8> data) noexcept {
  u32 c = ~u32{0};
  for (u8 b : data) {
    c ^= b;
    for (int k = 0; k < 8; ++k)
      c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

Result<usize, SzmError> encode_szm(const MemfileSlot& st, std::string_view name,
                                   std::string_view game_version,
                                   std::string_view sloperina_version,
                                   std::span<u8> out) noexcept {
  if (out.size() < sizeof(SzmHeader))
    return Err(SzmError::BufferTooSmall);

  SzmWriter o(out);
  // Reserve header space; filled in once body size & CRC-32 are known.
  SzmHeader zero_hdr{};
  o.write(zero_hdr);
  write_game_data(o, st);
  write_scalars(o, st);
  write_strings(o, st);
  write_state(o, st);
  write_camera(o, st);
  write_actors(o, st);
  write_actor_bb(o, st);
  write_cuccos(o, st);
  write_held(o, st);
  write_extra(o, st);
  write_hookshot(o, st);

  if (!o.ok)
    return Err(SzmError::BufferTooSmall);

  const usize total_size = o.w.pos();
  SzmHeader h{};
  std::memcpy(h.magic, kSzmMagic.data(), 4);
  h.format = kSzmFormat;
  h.header_size = static_cast<u16>(sizeof(SzmHeader));
  h.body_size = static_cast<u32>(total_size - sizeof(SzmHeader));
  h.body_crc = szm_crc32({out.data() + sizeof(SzmHeader), h.body_size});
  h.child = static_cast<i8>(szm_child(st));
  copy_padded_str(h.game, game_version);
  copy_padded_str(h.sloperina, sloperina_version);
  copy_padded_str(h.map, st.map.view());
  copy_padded_str(h.name, name);
  std::memcpy(out.data(), &h, sizeof(SzmHeader));
  return total_size;
}

Result<MemfileBuf, SzmError> encode_szm_alloc(const MemfileSlot& st, std::string_view name,
                                              std::string_view game_version,
                                              std::string_view sloperina_version,
                                              MemfilePool& pool) noexcept {
  const usize cap = sizeof(SzmHeader) + st.save_buf.size() +
                    st.s_scalar_count * szm::kScalarRecordSize +
                    st.s_str_count * szm::kStringRecordSize +
                    st.actor_count * szm::kActorRecordSize + st.actor_bb.size() +
                    st.cucco_count * szm::kCuccoRecordSize + st.held.actor_bb.size() +
                    st.held.ai_bb.size() + kCameraActionsMax * (16u + kActionBytes) +
                    sizeof(st.hookshot) + szm::kSlackBytes;
  auto buf = MemfileBuf::alloc(pool, cap);
  if (!buf)
    return Err(SzmError::OutOfMemory);
  auto sz = encode_szm(st, name, game_version, sloperina_version, buf.span());
  if (!sz)
    return Err(sz.error());
  buf.shrink(*sz);
  return buf;
}

Result<void, SzmError> decode_szm(std::span<const u8> in, MemfileSlot& out_slot,
                                  std::string_view expected_game_version,
                                  MemfilePool& pool) noexcept {
  out_slot.clear();

  if (in.size() < kSzmHeaderMin)
    return Err(SzmError::NotAMemfile);

  SzmHeader h{};
  std::memcpy(&h, in.data(), sizeof(SzmHeader));
  if (std::memcmp(h.magic, kSzmMagic.data(), 4) != 0 || h.header_size < kSzmHeaderMin ||
      h.header_size > in.size()) {
    return Err(SzmError::NotAMemfile);
  }

  if (h.format > kSzmFormat)
    return Err(SzmError::NeedsNewerSloperina);
  if (h.format < kSzmFormatMin)
    return Err(SzmError::OldTestBuild);

  h.game[sizeof(h.game) - 1] = '\0';
  if (!expected_game_version.empty() &&
      cstr_view(h.game, sizeof(h.game)) != expected_game_version) {
    return Err(SzmError::WrongGameVersion);
  }

  const usize body_avail = in.size() - h.header_size;
  if (h.body_size != body_avail ||
      szm_crc32({in.data() + h.header_size, h.body_size}) != h.body_crc) {
    return Err(SzmError::Damaged);
  }

  const auto fail = [&](SzmError e) noexcept {
    out_slot.clear();
    return Err(e);
  };
  bool have_state = false;
  bool seen_scalars = false;
  bool seen_strs = false;
  bool seen_actors = false;

  BinaryReader sections(in.subspan(h.header_size));
  while (!sections.eof()) {
    const auto tag_r = sections.read_le<u32>();
    const auto size_r = sections.read_le<u32>();
    const auto body_r = size_r.and_then([&](u32 n) { return sections.read_bytes(n); });
    if (!tag_r || !body_r)
      return fail(SzmError::Damaged);
    const u32 tag = *tag_r;
    const u32 size = *size_r;
    const u8* body = body_r->data();
    SzmReader sub{BinaryReader(*body_r)};

    if (tag == szm::kGameData) {
      if (out_slot.save_buf || size < 16u || size > kGdMaxSaveBuf)
        return fail(SzmError::UnreadableGameData);
      if (load_le<u32>(body) != kGdSaveMagic)
        return fail(SzmError::UnreadableGameData);
      if (!alloc_copy_pool(pool, out_slot.save_buf, *body_r))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kScalars && !seen_scalars) {
      seen_scalars = true;
      if (!decode_scalars(body, size, out_slot, pool))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kStrings && !seen_strs) {
      seen_strs = true;
      if (!decode_strings(body, size, out_slot, pool))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kState) {
      have_state = decode_state(sub, out_slot);
    } else if (tag == szm::kCamera) {
      decode_camera(sub, out_slot);
    } else if (tag == szm::kActors && !seen_actors) {
      seen_actors = true;
      if (!decode_actors(body, size, out_slot, pool))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kActorBb && !out_slot.actor_bb) {
      if (size > 0 && size <= kMemfileBbPoolMax && !alloc_copy_pool(pool, out_slot.actor_bb, *body_r))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kCucco && !out_slot.cuccos) {
      if (!decode_cuccos(body, size, out_slot, pool))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kHeld && !out_slot.held.valid) {
      if (!decode_held(sub, out_slot, pool))
        return fail(SzmError::OutOfMemory);
    } else if (tag == szm::kExtra) {
      decode_extra(sub, out_slot);
    } else if (tag == szm::kHookshot) {
      decode_hookshot(sub, out_slot);
    }
  }

  if (!out_slot.save_buf || !have_state)
    return fail(SzmError::Damaged);
  h.map[kGdStrLen - 1] = '\0';
  const auto map_sv = cstr_view(h.map, kGdStrLen);
  if (map_sv.empty())
    return fail(SzmError::Damaged);
  out_slot.map.assign(map_sv);
  out_slot.occupied = true;
  return {};
}

}  // namespace gz::features
