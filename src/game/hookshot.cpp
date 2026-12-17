#include "game/hookshot.hpp"

#include <cstring>
#include <span>

#include "core/binary.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/offsets.hpp"
#include "game/pouch.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr std::array<u16, kHookshotStates> kStateSize = {0x68, 0x58, 0x110, 0x78, 0x90, 0x68};
constexpr u32 kHitCheckKey = 0x72CE0D7Bu;
constexpr u32 kBulletKey = 0x59F6B911u;
constexpr u32 kBulletModeHook = 2u;
constexpr uptr kMaxVtableOff = 0x6000000u;

constexpr std::array<f32, 9> kIdentity3x3 = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f,
};

// Persistent .bss storage for restored bone names when a snapshot's bone string differs from the
// live pointer in rec+0x50 / cached+0x50.
constexpr usize kBoneSlots = 8;
std::array<std::array<char, kHookshotBoneMax>, kBoneSlots> g_restored_bone{};
std::array<std::array<char, kHookshotBoneMax>, kBoneSlots> g_restored_cached_bone{};

bool mapped(const GameEnv& env, uptr addr, usize len, bool write) noexcept {
  if (!env.mem || addr < 0x1000u || (addr & 7u) != 0)
    return false;
  return env.mem->is_mapped(addr, len,
                            write ? platform::MemPerm::ReadWrite : platform::MemPerm::Read);
}

u32 vtable_off(const GameEnv& env, uptr obj) noexcept {
  if (!env.valid() || obj < 0x1000u)
    return 0;
  const uptr vt = env.read_ptr(obj);
  if (vt < env.main_base || vt - env.main_base >= kMaxVtableOff)
    return 0;
  return static_cast<u32>(vt - env.main_base);
}

bool read_bytes_ok(const GameEnv& env, uptr addr, std::span<u8> dst) noexcept {
  return env.mem && env.mem->read_bytes(addr, dst).has_value();
}

bool write_bytes_ok(const GameEnv& env, uptr addr, std::span<const u8> src) noexcept {
  return env.mem && env.mem->write_bytes(addr, src).has_value();
}

bool read_cstr_buf(const GameEnv& env, uptr addr, std::span<char> dst) noexcept {
  if (dst.empty())
    return false;
  std::memset(dst.data(), 0, dst.size());
  if (!env.mem || addr < 0x1000u)
    return false;
  for (usize i = 0; i < dst.size(); ++i) {
    const auto ch = env.read_opt<char>(addr + i);
    if (!ch.has_value())
      return false;
    dst[i] = *ch;
    if (*ch == '\0')
      return true;
  }
  return false;
}

bool str_terminated(std::span<const char> s) noexcept {
  for (char c : s) {
    if (c == '\0')
      return true;
  }
  return false;
}

bool cstr_eq(std::span<const char> a, std::span<const char> b) noexcept {
  const std::string_view sa = cstr_view(a.data(), a.size());
  const std::string_view sb = cstr_view(b.data(), b.size());
  return sa == sb;
}

bool finite_f32(f32 v) noexcept {
  u32 bits = 0;
  std::memcpy(&bits, &v, sizeof(bits));
  return (bits & 0x7F800000u) != 0x7F800000u;
}

uptr find_bucket(const GameEnv& env, uptr link, u32 key) noexcept {
  const uptr ai = link ? env.follow(link, {off::kActorComponents, hsoff::kComponentsAi}).value_or(0) : 0;
  const auto count = ai ? env.read_opt<u32>(ai + hsoff::kAiBucketCount) : std::nullopt;
  if (!count.has_value() || *count == 0 || *count > hsoff::kMaxBuckets)
    return 0;
  const uptr buckets = env.read_ptr(ai + hsoff::kAiBuckets);
  if (!mapped(env, buckets, static_cast<usize>(*count) * hsoff::kBucketSize, false))
    return 0;
  for (u32 i = 0; i < *count; ++i) {
    const uptr b = buckets + static_cast<usize>(i) * hsoff::kBucketSize;
    if (env.read_or<u32>(b) == key)
      return b;
  }
  return 0;
}

uptr linked_actor(const GameEnv& env, uptr handle) noexcept {
  if (!mapped(env, handle, 0x18, false))
    return 0;
  const u32 id = env.read_or<u32>(handle + 0x10, 0xFFFFFFFFu);
  const uptr slot = env.read_ptr(handle + 8);
  if (id == 0xFFFFFFFFu || !mapped(env, slot, 0x50, false) || env.read_or<u32>(slot + 0x48) != id)
    return 0;
  const uptr actor = env.read_ptr(slot + 0x40);
  if (!mapped(env, actor, 0x3E0, false))
    return 0;
  return (env.read_or<u32>(actor + 0x18) == id && env.read_or<u32>(actor + 0x2C) < 7u) ? actor : 0;
}

u64 read_instance_id(const GameEnv& env, uptr actor) noexcept {
  const uptr pre = env.read_ptr(actor + 0x3D8);
  if (!pre)
    return 0;
  const u64 id = env.read_or<u64>(pre + 0x88);
  return (id == 0xFFFFFFFFFFFFFFFFull || id == 0xFFFFFFFFull) ? 0 : id;
}

uptr find_component(const GameEnv& env, uptr hook, std::array<uptr, kHookshotStates>& out_states) noexcept {
  const uptr c = env.follow(hook, {off::kActorComponents, 0x3D0}).value_or(0);
  if (!mapped(env, c, 0x2A4, true) || env.read_ptr(c + 0x18) != hook ||
      env.read_or<u32>(c + 0xD8) != 7u || !vtable_off(env, c)) {
    return 0;
  }
  for (usize i = 0; i < kHookshotStates; ++i) {
    const uptr s = env.read_ptr(c + 0x38 + i * 8);
    if (!mapped(env, s, kStateSize[i], true) || env.read_ptr(s + 0x18) != hook ||
        env.read_ptr(s + 0x48) != c || !vtable_off(env, s)) {
      return 0;
    }
    out_states[i] = s;
  }
  const u32 active = env.read_or<u32>(c + 0x24, 0xFFFFFFFFu);
  if (active >= kHookshotStates || env.read_ptr(c + 0x30) != out_states[active])
    return 0;
  return c;
}

uptr find_hitcheck(const GameEnv& env, uptr hook) noexcept {
  if (!env.valid() || !env.build->hs_vt_hitcheck)
    return 0;
  const uptr table = env.follow(hook, {off::kActorComponents, 0x338}).value_or(0);
  const uptr rows = table ? env.read_ptr(table + 0x20) : 0;
  const u32 count = table ? env.read_or<u32>(table + 0x2C) : 0;
  if (!count || count > 256u || !mapped(env, rows, static_cast<usize>(count) * 16u, false))
    return 0;
  for (u32 i = 0; i < count; ++i) {
    const uptr row = rows + static_cast<usize>(i) * 16u;
    if (env.read_or<u32>(row) != kHitCheckKey)
      continue;
    const uptr q = env.read_ptr(row + 8);
    if (mapped(env, q, 0xDA, true) && vtable_off(env, q) == *env.build->hs_vt_hitcheck)
      return q;
  }
  return 0;
}

bool hitcheck_is_empty(const GameEnv& env, uptr q) noexcept {
  if (!q || env.read_or<u16>(q + 0x94, 1) != 0 || env.read_or<u32>(q + 0xD0) != 0xFFFFFFFFu)
    return false;
  std::array<u8, 0x32> buf{};
  if (!read_bytes_ok(env, q + 0xA8, buf))
    return false;
  for (usize i = 0; i < buf.size(); ++i) {
    const usize off = 0xA8 + i;
    if ((off < 0xD0 || off >= 0xD4) && buf[i] != 0)
      return false;
  }
  return true;
}

uptr find_bullet(const GameEnv& env, uptr hook, uptr& out_body) noexcept {
  out_body = 0;
  if (!env.valid() || !env.build->hs_vt_bullet)
    return 0;
  const uptr root = env.follow(hook, {off::kActorComponents, 0x50, 0x20}).value_or(0);
  const uptr table = root ? env.read_ptr(root + 0xE0) : 0;
  const uptr rows = table ? env.read_ptr(table + 0x10) : 0;
  const u32 count = table ? env.read_or<u32>(table + 8) : 0;
  if (!count || count > 64u || !mapped(env, rows, static_cast<usize>(count) * 0x18u, false))
    return 0;
  for (u32 i = 0; i < count; ++i) {
    const uptr row = rows + static_cast<usize>(i) * 0x18u;
    if (env.read_or<u32>(row + 8) != kBulletKey)
      continue;
    const uptr bullet = env.read_ptr(row);
    const uptr body = env.read_ptr(root + 0x190);
    const uptr contacts = bullet ? env.read_ptr(bullet + 0xF0) : 0;
    if (!mapped(env, bullet, 0x138, true) || vtable_off(env, bullet) != *env.build->hs_vt_bullet ||
        !mapped(env, body, 0x178, true) || !vtable_off(env, body) ||
        !mapped(env, contacts, 0xA5, true)) {
      return 0;
    }
    out_body = body;
    return bullet;
  }
  return 0;
}

bool body_is_suppressed(const GameEnv& env, uptr body) noexcept {
  const uptr pending = env.read_ptr(body + 0x60);
  if (mapped(env, pending, 0x108, false) && (env.read_or<u64>(pending + 0x100) & (1ull << 19)))
    return (env.read_or<u32>(pending + 0xF8) & 1u) != 0;
  return (env.read_or<u64>(body + 0x70) & (1ull << 11)) != 0;
}

bool capture_ref(const GameEnv& env, uptr handle, uptr link, uptr hook,
                 HookshotActorRef& out) noexcept {
  out = HookshotActorRef{};
  if (!mapped(env, handle, 0x18, false))
    return false;
  out.flags = env.read_or<u16>(handle + 0x16);
  if (env.read_or<u32>(handle + 0x10, 0xFFFFFFFFu) == 0xFFFFFFFFu)
    return true;
  const uptr a = linked_actor(env, handle);
  if (!a)
    return false;
  if (a == link) {
    out.kind = HookshotRefKind::Link;
  } else if (a == hook) {
    out.kind = HookshotRefKind::Hook;
  } else {
    out.instance_id = read_instance_id(env, a);
    out.kind = out.instance_id ? HookshotRefKind::Banc : HookshotRefKind::Session;
    out.runtime_id = env.read_or<u32>(a + 0x18);
    if (!read_cstr_buf(env, env.read_ptr(a + 0x20), out.name))
      return false;
  }
  return true;
}

bool resolve_ref(const GameEnv& env, const HookshotActorRef& ref, uptr link, uptr hook,
                 bool allow_session, uptr& out_actor) noexcept {
  out_actor = 0;
  switch (ref.kind) {
    case HookshotRefKind::Empty:
      return true;
    case HookshotRefKind::Link:
      out_actor = link;
      break;
    case HookshotRefKind::Hook:
      out_actor = hook;
      break;
    case HookshotRefKind::Banc:
    case HookshotRefKind::Session: {
      if (ref.kind == HookshotRefKind::Session && !allow_session)
        return false;
      if (!str_terminated(ref.name))
        return false;
      const std::string_view name = cstr_view(ref.name.data(), ref.name.size());
      std::array<uptr, 256> actors{};
      const usize n = actors_named(name, actors);
      if (n >= actors.size())
        return false;
      usize matches = 0;
      for (usize i = 0; i < n; ++i) {
        const uptr a = actors[i];
        if (!mapped(env, a, 0x3E0, false) || env.read_or<u32>(a + 0x2C) >= 7u)
          continue;
        const bool ok = (ref.kind == HookshotRefKind::Banc)
                            ? (read_instance_id(env, a) == ref.instance_id)
                            : (env.read_or<u32>(a + 0x18) == ref.runtime_id);
        if (ok) {
          out_actor = a;
          ++matches;
        }
      }
      if (matches != 1)
        return false;
      break;
    }
  }
  if (!out_actor)
    return false;
  const uptr slot = env.read_ptr(out_actor + 0x1B0);
  return mapped(env, slot, 0x50, false) && env.read_ptr(slot + 0x40) == out_actor &&
         env.read_or<u32>(slot + 0x48) == env.read_or<u32>(out_actor + 0x18);
}

bool bind_actor_link(const GameEnv& env, uptr handle, uptr actor, u16 flags) noexcept {
  if (!env.valid() || !env.build->hs_actor_link_bind)
    return false;
  const bool res = call_game<bool(uptr, uptr, u32)>(env.main_base, *env.build->hs_actor_link_bind,
                                                    handle, actor, static_cast<u32>(flags));
  if (!actor)
    return env.read_or<u32>(handle + 0x10) == 0xFFFFFFFFu;
  return res && env.read_or<u32>(handle + 0x10) == env.read_or<u32>(actor + 0x18) &&
         env.read_ptr(handle + 8) == env.read_ptr(actor + 0x1B0);
}

bool copy_state_scalars(const GameEnv& env, std::array<u8, kHookshotRecordSize>& buf, uptr state,
                        usize index, bool restore) noexcept {
  const usize end = (index == 2) ? 0xF8u : static_cast<usize>(kStateSize[index]);
  const std::array<usize, 3> begin = {0x08u, 0x20u, 0x50u};
  const std::array<usize, 3> len = {0x10u, 0x21u, end - 0x50u};
  for (usize i = 0; i < 3; ++i) {
    if (restore) {
      if (!write_bytes_ok(env, state + begin[i], std::span<const u8>(buf.data() + begin[i], len[i])))
        return false;
    } else {
      if (!read_bytes_ok(env, state + begin[i], std::span<u8>(buf.data() + begin[i], len[i])))
        return false;
    }
  }
  return true;
}

bool snapshot_valid(const GameEnv& env, const HookshotRecordSnapshot& snap) noexcept {
  if (snap.version != kHookshotSnapshotVersion)
    return false;
  if (snap.key != kLongshotKey && snap.key != kHookshotKey)
    return false;
  if (!str_terminated(snap.bone))
    return false;
  if (snap.have_hook) {
    if (!snap.component_vtable || snap.current_state >= kHookshotStates)
      return false;
    if (!str_terminated(snap.cached_bone))
      return false;
    for (f32 v : snap.pos) {
      if (!finite_f32(v))
        return false;
    }
    for (f32 v : snap.rot) {
      if (!finite_f32(v))
        return false;
    }
    if (snap.bullet_vtable) {
      if (!env.build->hs_vt_bullet || snap.bullet_vtable != *env.build->hs_vt_bullet ||
          !snap.body_vtable || snap.bullet_mode != kBulletModeHook || snap.bullet_enabled > 1u ||
          snap.body_suppressed > 1u) {
        return false;
      }
      for (f32 v : snap.bullet_motion) {
        if (!finite_f32(v))
          return false;
      }
      for (usize i = 15; i < 18; ++i) {
        if (snap.bullet_motion[i] != 0.0f || snap.bullet_motion[i + 18] != 0.0f)
          return false;
      }
    }
  }
  return true;
}

bool apply_bone_ptr(const GameEnv& env, uptr ptr_addr, std::span<const char> bone,
                    std::array<char, kHookshotBoneMax>& slot) noexcept {
  std::array<char, kHookshotBoneMax> existing{};
  if (read_cstr_buf(env, env.read_ptr(ptr_addr), existing) && cstr_eq(existing, bone))
    return true;
  std::memcpy(slot.data(), bone.data(), slot.size());
  slot.back() = '\0';
  return env.mem->write<uptr>(ptr_addr, reinterpret_cast<uptr>(slot.data())).has_value();
}

bool restore_bullet(const GameEnv& env, uptr bullet, uptr body,
                    const HookshotRecordSnapshot& snap) noexcept {
  const auto& b = *env.build;
  call_game<void(uptr, const f32*)>(env.main_base, *b.hs_bullet_set_pos, bullet,
                                    snap.bullet_motion.data());
  call_game<void(uptr, const f32*)>(env.main_base, *b.hs_bullet_set_rot, bullet,
                                    snap.bullet_motion.data() + 3);
  call_game<void(uptr, const f32*)>(env.main_base, *b.hs_bullet_set_vel, bullet,
                                    snap.bullet_motion.data() + 12);
  call_game<void(uptr, const f32*)>(env.main_base, *b.hs_bullet_set_ang_vel, bullet,
                                    snap.bullet_motion.data() + 15);
  if (!write_bytes_ok(env, bullet + 0x94,
                      bytes_of(snap.bullet_motion.data() + 18, 18 * sizeof(f32)))) {
    return false;
  }
  call_game<void(uptr, bool)>(env.main_base, b.cct_force_no_hit, body, snap.body_suppressed != 0);
  if (snap.bullet_enabled)
    call_game<void(uptr)>(env.main_base, *b.hs_bullet_enable, bullet);

  std::array<f32, 36> actual{};
  if (!read_bytes_ok(env, bullet + 0x4C, bytes_of(actual)))
    return false;
  if (std::memcmp(actual.data(), snap.bullet_motion.data(), sizeof(actual)) != 0)
    return false;
  return (env.read_or<u32>(bullet + 0x48) & 1u) == snap.bullet_enabled &&
         body_is_suppressed(env, body) == (snap.body_suppressed != 0);
}

usize bone_slot_index(u32 key, u32 index) noexcept {
  const usize base = (key == kLongshotKey) ? 0u : 4u;
  return (base + (index & 3u)) % kBoneSlots;
}

}  // namespace

std::string_view hookshot_error_str(HookshotError e) noexcept {
  switch (e) {
    case HookshotError::Unsupported:
      return "unsupported game version";
    case HookshotError::NoLink:
      return "Link not loaded";
    case HookshotError::NoRecord:
      return "no hookshot record";
    case HookshotError::ActiveShot:
      return "hookshot shot in progress";
    case HookshotError::InvalidSnapshot:
      return "invalid snapshot";
    case HookshotError::InvalidHook:
      return "no Shootable_Hook actor";
    case HookshotError::InvalidComponent:
      return "invalid ShootableComponent";
    case HookshotError::InvalidBullet:
      return "invalid Bullet controller";
    case HookshotError::InvalidQuery:
      return "invalid HitCheck query";
    case HookshotError::UnresolvedRef:
      return "unresolved actor reference";
    case HookshotError::BindFailed:
      return "actor link bind failed";
    case HookshotError::MoveFailed:
      return "actor move failed";
    case HookshotError::BulletFailed:
      return "bullet restore failed";
  }
  return "unknown error";
}

uptr hookshot_weapon_record(const GameEnv& env, u32 key) noexcept {
  if (!env)
    return 0;
  const uptr link = link_actor();
  const uptr b = find_bucket(env, link, key);
  if (!b || env.read_or<u32>(b + 8) == 0)
    return 0;
  const uptr rec = env.read_ptr(b + hsoff::kBucketRecords);
  return mapped(env, rec, kHookshotRecordSize, false) ? rec : 0;
}

bool hookshot_apply_supported(const GameEnv& env) noexcept {
  if (!env.valid())
    return false;
  const auto& b = *env.build;
  return b.hs_actor_link_bind && b.hs_vt_hitcheck && b.hs_vt_bullet && b.hs_bullet_enable &&
         b.hs_bullet_disable && b.hs_bullet_set_pos && b.hs_bullet_set_rot &&
         b.hs_bullet_set_vel && b.hs_bullet_set_ang_vel;
}

std::optional<HookshotHandle> resolve_hookshot(const GameEnv& env, u32 key, u32 index) noexcept {
  if (!env.valid())
    return std::nullopt;
  const uptr link = link_actor();
  if (!link)
    return std::nullopt;
  const uptr b = find_bucket(env, link, key);
  if (!b)
    return std::nullopt;
  const u32 count = env.read_or<u32>(b + 8);
  const uptr recs = env.read_ptr(b + hsoff::kBucketRecords);
  if (index >= count || !mapped(env, recs, static_cast<usize>(count) * kHookshotRecordSize, true))
    return std::nullopt;

  HookshotHandle h{};
  h.link = link;
  h.bucket = b;
  h.rec = recs + static_cast<usize>(index) * kHookshotRecordSize;
  h.key = key;
  h.index = index;
  h.bucket_count = count;
  h.hook = linked_actor(env, h.rec + hsoff::kRecHookLink);
  if (h.hook) {
    std::array<char, 32> name{};
    if (!read_cstr_buf(env, env.read_ptr(h.hook + 0x20), name) ||
        cstr_view(name.data(), name.size()) != "Shootable_Hook") {
      return std::nullopt;
    }
    h.comp = find_component(env, h.hook, h.states);
    if (!h.comp)
      return std::nullopt;
    h.bullet = find_bullet(env, h.hook, h.body);
    h.query = find_hitcheck(env, h.hook);
  }
  return h;
}

std::optional<HookshotHandle> resolve_preferred_hookshot(const GameEnv& env) noexcept {
  const bool has_longshot = pouch_stock("Item_Longshot") > 0;
  const std::array<u32, 2> order = has_longshot ? std::array<u32, 2>{kLongshotKey, kHookshotKey}
                                                : std::array<u32, 2>{kHookshotKey, kLongshotKey};
  for (u32 key : order) {
    if (auto h = resolve_hookshot(env, key, 0); h && h->hook && h->comp)
      return h;
  }
  return std::nullopt;
}

std::optional<HookshotRecordSnapshot> capture_hookshot(const GameEnv& env, const HookshotHandle& h,
                                                       bool tracked_storage) noexcept {
  if (!env.valid() || !h.rec || !h.bucket)
    return std::nullopt;

  HookshotRecordSnapshot r{};
  r.version = kHookshotSnapshotVersion;
  r.key = h.key;
  r.index = h.index;
  r.bucket_count = h.bucket_count;
  r.tracked_storage = tracked_storage ? 1u : 0u;

  if (!read_bytes_ok(env, h.bucket + hsoff::kBucketTail, r.bucket) ||
      !read_bytes_ok(env, h.rec + 0x10, std::span<u8>(r.record.data() + 0x10, 4)) ||
      !read_bytes_ok(env, h.rec + 0x58, std::span<u8>(r.record.data() + 0x58, 0xA0)) ||
      !read_cstr_buf(env, env.read_ptr(h.rec + hsoff::kRecBone), r.bone) ||
      !capture_ref(env, h.rec + hsoff::kRecAttachLink, h.link, h.hook, r.attachment)) {
    return std::nullopt;
  }

  if (!h.hook) {
    if (env.read_or<u32>(h.rec + hsoff::kRecHookLink + 0x10) != 0xFFFFFFFFu)
      return std::nullopt;
    return r;
  }
  if (!h.comp)
    return std::nullopt;

  r.have_hook = 1u;
  if (h.bullet && h.body) {
    if ((env.read_or<u32>(h.bullet + 0x48) & ~1u) != 0)
      return std::nullopt;
    r.bullet_vtable = vtable_off(env, h.bullet);
    r.body_vtable = vtable_off(env, h.body);
    r.bullet_mode = env.read_or<u32>(h.bullet + 0xF8);
    r.bullet_enabled = static_cast<u8>(env.read_or<u32>(h.bullet + 0x48) & 1u);
    r.body_suppressed = body_is_suppressed(env, h.body) ? 1u : 0u;
    if (!read_bytes_ok(env, h.bullet + 0x4C, bytes_of(r.bullet_motion)))
      return std::nullopt;
  }

  if (h.query && hitcheck_is_empty(env, h.query)) {
    r.empty_query_vtable = vtable_off(env, h.query);
    if (!read_bytes_ok(env, h.query + 0x4C, bytes_of(r.query_origin)) ||
        !read_bytes_ok(env, h.query + 0x58, bytes_of(r.query_direction))) {
      return std::nullopt;
    }
  }

  const uptr cached = h.comp + 0x168;
  if (!read_bytes_ok(env, cached + 0x10, std::span<u8>(r.cached_record.data() + 0x10, 4)) ||
      !read_bytes_ok(env, cached + 0x58, std::span<u8>(r.cached_record.data() + 0x58, 0xA0)) ||
      !read_cstr_buf(env, env.read_ptr(cached + hsoff::kRecBone), r.cached_bone) ||
      !capture_ref(env, cached + hsoff::kRecHookLink, h.link, h.hook, r.cached_hook) ||
      !capture_ref(env, cached + hsoff::kRecAttachLink, h.link, h.hook, r.cached_attachment)) {
    return std::nullopt;
  }

  if (!read_bytes_ok(env, h.comp + 0x100, std::span<u8>(r.component_vectors.data(), 24)) ||
      !read_bytes_ok(env, h.comp + 0x12C, std::span<u8>(r.component_vectors.data() + 24, 24)) ||
      !read_bytes_ok(env, h.comp + 0x264, r.component_motion) ||
      !read_bytes_ok(env, h.comp + 0x20, r.component_flags) ||
      !read_bytes_ok(env, h.comp + 0x260, r.component_tail) ||
      !read_bytes_ok(env, h.hook + off::kActorPos, bytes_of(r.pos)) ||
      !read_bytes_ok(env, h.hook + off::kActorRot, bytes_of(r.rot))) {
    return std::nullopt;
  }

  r.component_vtable = vtable_off(env, h.comp);
  r.current_state = env.read_or<u32>(h.comp + 0x24);
  for (usize i = 0; i < kHookshotStates; ++i) {
    r.states[i].vtable = vtable_off(env, h.states[i]);
    if (!copy_state_scalars(env, r.states[i].data, h.states[i], i, false))
      return std::nullopt;
  }
  if (!capture_ref(env, h.states[2] + 0xF8, h.link, h.hook, r.hit))
    return std::nullopt;

  if (!snapshot_valid(env, r))
    return std::nullopt;
  return r;
}

void make_synthetic_hookshot(HookshotRecordSnapshot& snap, Vec3 pos, Vec3 link_pos) noexcept {
  snap.pos = {pos.x, pos.y, pos.z};
  snap.rot = kIdentity3x3;

  const u32 zero32 = 0u;
  const u32 one32 = 1u;
  const u32 two32 = 2u;
  const u32 three32 = 3u;
  const f32 one_f = 1.0f;

  std::memcpy(snap.bucket.data() + 4, &zero32, 4);

  Vec3 dir = pos - link_pos;
  const f32 len_sq = dir.len_sq();
  if (len_sq > 1e-6f) {
    const f32 inv = 0.25f / fast_sqrtf(len_sq);
    dir = {dir.x * inv, dir.y * inv, dir.z * inv};
  } else {
    dir = {0.0f, 0.0f, 0.25f};
  }

  std::memcpy(snap.record.data() + 0x10, &two32, 4);
  std::memcpy(snap.record.data() + 0x7C, &dir, sizeof(Vec3));
  std::memcpy(snap.record.data() + hsoff::kRecStart, &link_pos, sizeof(Vec3));
  std::memcpy(snap.record.data() + hsoff::kRecTarget, &pos, sizeof(Vec3));
  std::memcpy(snap.record.data() + 0xBC, &two32, 4);
  std::memcpy(snap.record.data() + 0xCC, &one32, 4);
  std::memcpy(snap.record.data() + 0xD0, &one32, 4);
  std::memcpy(snap.record.data() + 0xD4, &one32, 4);
  snap.record[hsoff::kRecActive] = 0;
  snap.record[hsoff::kRecFlags] = 0x6Au;
  snap.record[0xDA] = 1u;
  snap.record[hsoff::kRecState] = 0;
  snap.record[hsoff::kRecRequest] = 0;
  snap.record[hsoff::kRecReady] = 0;
  snap.record[0xF4] = 0x07u;

  std::memcpy(snap.cached_record.data() + 0x58, snap.record.data() + 0x58, 0xA0);
  snap.cached_record[hsoff::kRecFlags] = 0x2Au;
  snap.cached_record[0xDA] = 0u;
  snap.cached_record[hsoff::kRecReady] = 1u;
  snap.cached_bone = snap.bone;
  snap.cached_hook.kind = HookshotRefKind::Hook;
  snap.cached_attachment = snap.attachment;

  snap.current_state = 0;
  std::memcpy(snap.component_flags.data() + 0x00, &three32, 4);
  std::memcpy(snap.component_flags.data() + 0x04, &zero32, 4);
  std::memcpy(snap.component_flags.data() + 0x08, &one32, 4);
  snap.component_tail[0] = 0x0Eu;
  snap.component_tail[2] = 0x01u;

  std::memcpy(snap.states[0].data.data() + 0x08, &one_f, 4);
  snap.states[0].data[0x60] = 0u;
  std::memcpy(snap.states[1].data.data() + 0x10, &one_f, 4);
  snap.hit = HookshotActorRef{};

  snap.query_origin = {pos.x, pos.y, pos.z};
  snap.query_direction = {0.0f, 0.0f, 1.0f};

  snap.bullet_enabled = 1u;
  snap.body_suppressed = 1u;
  snap.bullet_motion.fill(0.0f);
  for (usize base : {usize{0}, usize{18}}) {
    snap.bullet_motion[base + 0] = pos.x;
    snap.bullet_motion[base + 1] = pos.y;
    snap.bullet_motion[base + 2] = pos.z;
    for (usize i = 0; i < 9; ++i)
      snap.bullet_motion[base + 3 + i] = snap.rot[i];
  }

  snap.tracked_storage = 1u;
}

Result<void, HookshotError> apply_hookshot(const GameEnv& env, const HookshotHandle& h,
                                           const HookshotRecordSnapshot& snap,
                                           bool allow_session_refs) noexcept {
  if (!hookshot_apply_supported(env))
    return Err(HookshotError::Unsupported);
  if (!h.link)
    return Err(HookshotError::NoLink);
  if (!h.rec || !h.bucket)
    return Err(HookshotError::NoRecord);
  if (!snapshot_valid(env, snap))
    return Err(HookshotError::InvalidSnapshot);

  // Preflight: validate all live targets & resolve actor links before mutating anything.
  if (snap.have_hook) {
    if (!h.hook)
      return Err(HookshotError::InvalidHook);
    if (!h.comp || vtable_off(env, h.comp) != snap.component_vtable)
      return Err(HookshotError::InvalidComponent);
    for (usize i = 0; i < kHookshotStates; ++i) {
      if (vtable_off(env, h.states[i]) != snap.states[i].vtable)
        return Err(HookshotError::InvalidComponent);
    }
    if (snap.bullet_vtable) {
      if (!h.bullet || !h.body || vtable_off(env, h.body) != snap.body_vtable ||
          env.read_or<u32>(h.bullet + 0xF8) != snap.bullet_mode ||
          (env.read_or<u32>(h.bullet + 0x48) & ~1u) != 0) {
        return Err(HookshotError::InvalidBullet);
      }
    }
    if (snap.empty_query_vtable) {
      if (!h.query || vtable_off(env, h.query) != snap.empty_query_vtable)
        return Err(HookshotError::InvalidQuery);
    }
  }

  uptr attachment_actor = 0;
  uptr hit_actor = 0;
  uptr cached_hook_actor = 0;
  uptr cached_attach_actor = 0;
  if (!resolve_ref(env, snap.attachment, h.link, h.hook, allow_session_refs, attachment_actor) ||
      !resolve_ref(env, snap.hit, h.link, h.hook, allow_session_refs, hit_actor)) {
    return Err(HookshotError::UnresolvedRef);
  }
  if (snap.have_hook) {
    if (!resolve_ref(env, snap.cached_hook, h.link, h.hook, allow_session_refs, cached_hook_actor) ||
        !resolve_ref(env, snap.cached_attachment, h.link, h.hook, allow_session_refs,
                     cached_attach_actor)) {
      return Err(HookshotError::UnresolvedRef);
    }
  }

  // Commit phase.
  if (!bind_actor_link(env, h.rec + hsoff::kRecAttachLink, attachment_actor, snap.attachment.flags))
    return Err(HookshotError::BindFailed);

  const usize bslot = bone_slot_index(snap.key, snap.index);

  if (snap.have_hook) {
    if (!bind_actor_link(env, h.states[2] + 0xF8, hit_actor, snap.hit.flags))
      return Err(HookshotError::BindFailed);

    if (snap.bullet_vtable && h.bullet)
      call_game<void(uptr)>(env.main_base, *env.build->hs_bullet_disable, h.bullet);

    const uptr cached = h.comp + 0x168;
    if (!bind_actor_link(env, cached + hsoff::kRecHookLink, cached_hook_actor,
                         snap.cached_hook.flags) ||
        !bind_actor_link(env, cached + hsoff::kRecAttachLink, cached_attach_actor,
                         snap.cached_attachment.flags)) {
      return Err(HookshotError::BindFailed);
    }

    const uptr phys = env.follow(h.hook, {off::kActorComponents, 0x50}).value_or(0);
    if (!mapped(env, phys, 0x40, false) ||
        !call_game<bool(uptr, const f32*, const f32*, bool)>(
            env.main_base, env.build->actor_force_set_pos, phys, snap.pos.data(), snap.rot.data(),
            true)) {
      return Err(HookshotError::MoveFailed);
    }

    for (usize i = 0; i < kHookshotStates; ++i) {
      auto copy = snap.states[i].data;
      if (!copy_state_scalars(env, copy, h.states[i], i, true))
        return Err(HookshotError::InvalidComponent);
    }

    if (!apply_bone_ptr(env, cached + hsoff::kRecBone, snap.cached_bone,
                        g_restored_cached_bone[bslot]) ||
        !write_bytes_ok(env, cached + 0x10, std::span<const u8>(snap.cached_record.data() + 0x10, 4)) ||
        !write_bytes_ok(env, cached + 0x58, std::span<const u8>(snap.cached_record.data() + 0x58, 0xA0)) ||
        !write_bytes_ok(env, h.comp + 0x100, std::span<const u8>(snap.component_vectors.data(), 24)) ||
        !write_bytes_ok(env, h.comp + 0x12C, std::span<const u8>(snap.component_vectors.data() + 24, 24)) ||
        !write_bytes_ok(env, h.comp + 0x264, snap.component_motion) ||
        !write_bytes_ok(env, h.comp + 0x20, snap.component_flags) ||
        !write_bytes_ok(env, h.comp + 0x260, snap.component_tail) ||
        !env.mem->write<uptr>(h.comp + 0x30, h.states[snap.current_state]).has_value()) {
      return Err(HookshotError::InvalidComponent);
    }

    if (snap.empty_query_vtable && h.query) {
      std::array<u8, 0x32> zero_res{};
      const u32 invalid_body = 0xFFFFFFFFu;
      std::memcpy(zero_res.data() + (0xD0 - 0xA8), &invalid_body, 4);
      if (!write_bytes_ok(env, h.query + 0x4C, bytes_of(snap.query_origin)) ||
          !write_bytes_ok(env, h.query + 0x58, bytes_of(snap.query_direction)) ||
          !write_bytes_ok(env, h.query + 0xA8, zero_res) ||
          !env.mem->write<u16>(h.query + 0x94, 0u).has_value()) {
        return Err(HookshotError::InvalidQuery);
      }
    }
  }

  if (!apply_bone_ptr(env, h.rec + hsoff::kRecBone, snap.bone, g_restored_bone[bslot]) ||
      !write_bytes_ok(env, h.rec + 0x10, std::span<const u8>(snap.record.data() + 0x10, 4)) ||
      !write_bytes_ok(env, h.rec + 0x58, std::span<const u8>(snap.record.data() + 0x58, 0xA0)) ||
      !write_bytes_ok(env, h.bucket + hsoff::kBucketTail, snap.bucket)) {
    return Err(HookshotError::NoRecord);
  }

  if (snap.have_hook && snap.bullet_vtable && h.bullet && h.body) {
    if (!restore_bullet(env, h.bullet, h.body, snap))
      return Err(HookshotError::BulletFailed);
  }

  return {};
}

Result<u32, HookshotError> set_hookshot_storage_at(const GameEnv& env, Vec3 pos) noexcept {
  if (!hookshot_apply_supported(env))
    return Err(HookshotError::Unsupported);
  const auto h = resolve_preferred_hookshot(env);
  if (!h)
    return Err(link_actor() ? HookshotError::NoRecord : HookshotError::NoLink);
  if (env.read_or<u8>(h->rec + hsoff::kRecActive) != 0)
    return Err(HookshotError::ActiveShot);
  if (!h->bullet || !h->body)
    return Err(HookshotError::InvalidBullet);

  auto snap = capture_hookshot(env, *h, false);
  if (!snap)
    return Err(HookshotError::InvalidComponent);

  const Vec3 link_pos = env.read_or<Vec3>(h->link + off::kActorPos, pos);
  make_synthetic_hookshot(*snap, pos, link_pos);
  if (h->query && snap->empty_query_vtable == 0)
    snap->empty_query_vtable = vtable_off(env, h->query);

  if (auto r = apply_hookshot(env, *h, *snap, true); !r)
    return Err(r.error());

  platform::log_printf("hs storage: set %08x at %.2f, %.2f, %.2f", h->key, pos.x, pos.y, pos.z);
  return h->key;
}

}  // namespace gz::game
