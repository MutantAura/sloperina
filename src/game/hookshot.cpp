#include "game/hookshot.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <span>
#include <type_traits>

#include "core/binary.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/offsets.hpp"
#include "game/phive.hpp"
#include "game/pouch.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::game {

static_assert(std::is_trivially_copyable_v<HookshotRecordSnapshot>);

namespace {

constexpr std::array<u16, kHookshotStates> kStateSize = {0x68, 0x58, 0x110, 0x78, 0x90, 0x68};
constexpr u32 kHitCheckKey = 0x72CE0D7Bu;
constexpr u32 kBulletKey = 0x59F6B911u;
constexpr u32 kBulletModeHook = 2u;

constexpr std::array<f32, 9> kIdentity3x3 = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f,
};

// Actor / handle / slot layout.
constexpr u32 kActorMaxState = 7u;
constexpr usize kActorMappedSize = 0x3E0;
constexpr usize kLinkHandleSize = 0x18;
constexpr u32 kLinkSlotPtr = 0x08;
constexpr u32 kLinkRuntimeId = 0x10;
constexpr u32 kLinkFlags = 0x16;
constexpr u32 kLinkEmptyId = 0xFFFFFFFFu;
constexpr usize kLinkSlotSize = 0x50;
constexpr u32 kLinkSlotActor = 0x40;
constexpr u32 kLinkSlotRuntimeId = 0x48;

// Link's Shootable manager: [[link+components]+0x3D8] holds the weapon buckets.
constexpr u32 kBucketComponentsAi = 0x3D8;
constexpr u32 kBucketAiBuckets = 0x20;
constexpr u32 kBucketAiBucketCount = 0x2C;
constexpr usize kBucketStride = 0x38;
constexpr u32 kBucketMaxBuckets = 64;
constexpr u32 kBucketRecordCount = 0x08;
constexpr u32 kBucketRecords = 0x10;
constexpr u32 kBucketTail = 0x24;
constexpr usize kBucketTailField = 0x04;

// Shootable record offsets.
constexpr u32 kRecMode = 0x10;
constexpr u32 kRecHookLink = 0x20;
constexpr u32 kRecAttachLink = 0x38;
constexpr u32 kRecBone = 0x50;
constexpr u32 kRecScalarBlock = 0x58;
constexpr u32 kRecScalarBlockLen = 0xA0;
constexpr usize kRecDir = 0x7C;
constexpr usize kRecPhase = 0xBC;
constexpr usize kRecFlagCC = 0xCC;
constexpr usize kRecFlagD0 = 0xD0;
constexpr usize kRecFlagD4 = 0xD4;
constexpr usize kRecFlags = 0xD9;
constexpr usize kRecFlagDA = 0xDA;
constexpr usize kRecRequest = 0xDF;
constexpr usize kRecFlagF4 = 0xF4;

// ShootableComponent & state offsets.
constexpr u32 kCompSlot = 0x3D0;
constexpr usize kCompSize = 0x2A4;
constexpr u32 kCompOwner = 0x18;
constexpr u32 kCompFlags = 0x20;
constexpr u32 kCompActiveStateIdx = 0x24;
constexpr u32 kCompActiveStatePtr = 0x30;
constexpr u32 kCompStates = 0x38;
constexpr u32 kCompType = 0xD8;
constexpr u32 kCompExpectedType = 7u;
constexpr u32 kCompVectorsA = 0x100;
constexpr u32 kCompVectorsB = 0x12C;
constexpr u32 kCompCachedRecord = 0x168;
constexpr u32 kCompTail = 0x260;
constexpr u32 kCompMotion = 0x264;
constexpr usize kStateFlightIndex = 2;
constexpr u32 kStateOwner = 0x18;
constexpr u32 kStateComp = 0x48;
constexpr usize kStateIdleTimer = 0x08;
constexpr usize kStateIdleFlag = 0x60;
constexpr usize kStateReadyTimer = 0x10;
constexpr u32 kStateFlightHitLink = 0xF8;

// HitCheck query offsets.
constexpr u32 kQueryTableSlot = 0x338;
constexpr u32 kQueryTableRows = 0x20;
constexpr u32 kQueryTableCount = 0x2C;
constexpr usize kQueryRowStride = 0x10;
constexpr u32 kQueryRowQueryPtr = 0x08;
constexpr u32 kQueryMaxRows = 256u;
constexpr usize kQuerySize = 0xDA;
constexpr u32 kQueryOrigin = 0x4C;
constexpr u32 kQueryDirection = 0x58;
constexpr u32 kQueryStatus = 0x94;
constexpr u32 kQueryResult = 0xA8;
constexpr usize kQueryResultSize = 0x32;
constexpr u32 kQueryResultBodyId = 0xD0;
constexpr u32 kQueryInvalidBodyId = 0xFFFFFFFFu;

// Bullet controller & body offsets.
constexpr u32 kBulletPhysCompSlot = 0x50;
constexpr usize kBulletPhysCompSize = 0x40;
constexpr u32 kBulletRootOffset = 0x20;
constexpr u32 kBulletTablePtr = 0xE0;
constexpr u32 kBulletTableCount = 0x08;
constexpr u32 kBulletTableRows = 0x10;
constexpr usize kBulletRowStride = 0x18;
constexpr u32 kBulletRowKey = 0x08;
constexpr u32 kBulletMaxRows = 64u;
constexpr u32 kBulletBodyPtr = 0x190;
constexpr usize kBulletBodySize = 0x178;
constexpr usize kBulletSize = 0x138;
constexpr u32 kBulletContactsPtr = 0xF0;
constexpr usize kBulletContactsSize = 0xA5;
constexpr u32 kBulletEnabledFlags = 0x48;
constexpr u32 kBulletCurrMotion = 0x4C;
constexpr u32 kBulletPrevMotion = 0x94;
constexpr u32 kBulletMode = 0xF8;

struct Slice {
  u32 off;
  u32 len;
};

constexpr std::array<Slice, 2> kRecordSlices{{
    {kRecMode, 4u},
    {kRecScalarBlock, kRecScalarBlockLen},
}};

// The byte ranges of state object `index` that are captured and restored; the Flight state's last
// range runs to the end of the snapshot buffer.
std::array<Slice, 3> state_slices(usize index) noexcept {
  const u32 end = (index == kStateFlightIndex) ? static_cast<u32>(kHookshotRecordSize)
                                               : static_cast<u32>(kStateSize[index]);
  return {{{0x08u, 0x10u}, {0x20u, 0x21u}, {0x50u, end - 0x50u}}};
}

// The ShootableComponent byte ranges copied verbatim between the component and its snapshot.
template <typename Comp>
auto comp_fields(Comp& c) noexcept {
  using B = std::conditional_t<std::is_const_v<Comp>, const u8, u8>;
  struct Field {
    u32 off;
    std::span<B> bytes;
  };
  return std::array<Field, 5>{{
      {kCompVectorsA, c.vectors_a},
      {kCompVectorsB, c.vectors_b},
      {kCompMotion, c.motion},
      {kCompFlags, bytes_of(c.flags)},
      {kCompTail, c.tail},
  }};
}

// Persistent .bss storage, one per weapon, for restored bone names when a snapshot's bone string
// differs from the live pointer in rec+0x50 / cached+0x50.
std::array<std::array<char, kHookshotBoneMax>, kHookshotWeapons.size()> g_restored_bone{};
std::array<std::array<char, kHookshotBoneMax>, kHookshotWeapons.size()> g_restored_cached_bone{};

template <usize Off, typename T, usize N>
  requires std::is_trivially_copyable_v<T>
void put_at(std::array<u8, N>& buf, const T& val) noexcept {
  static_assert(Off + sizeof(T) <= N);
  store_le(buf.data() + Off, val);
}

template <bool Write, typename Buf>
bool rw_slices(const GameEnv& env, uptr base, Buf&& buf, std::span<const Slice> slices) noexcept {
  for (const Slice s : slices) {
    bool ok = false;
    if constexpr (Write)
      ok = env.write_bytes(base + s.off, std::span<const u8>(buf).subspan(s.off, s.len));
    else
      ok = env.read_bytes(base + s.off, std::span<u8>(buf).subspan(s.off, s.len));
    if (!ok)
      return false;
  }
  return true;
}

// Reads the guest string at `addr` into `dst`, zero-padded; false if it does not fit with its NUL.
template <usize N>
bool read_cstr_into(const GameEnv& env, uptr addr, std::array<char, N>& dst) noexcept {
  dst = {};
  const auto s = env.read_cstr<N + 1>(addr);
  if (!s || s->size() >= N)
    return false;
  copy_to_array(dst, s->view());
  return true;
}

bool str_terminated(std::span<const char> s) noexcept {
  return std::ranges::contains(s, '\0');
}

bool all_finite(std::span<const f32> xs) noexcept {
  return std::ranges::all_of(xs, [](f32 v) {
    return (std::bit_cast<u32>(v) & 0x7F800000u) != 0x7F800000u;
  });
}

constexpr std::array<u8, kQueryResultSize> empty_hit_result() noexcept {
  std::array<u8, kQueryResultSize> buf{};
  store_le(buf.data() + (kQueryResultBodyId - kQueryResult), kQueryInvalidBodyId);
  return buf;
}

// The first of `count` rows of `stride` bytes at `rows` whose u32 at `key_off` is `key`; 0 if none,
// or if `count` is 0, over `max` or the rows are unmapped.
uptr find_row(const GameEnv& env, uptr rows, u32 count, u32 max, usize stride, u32 key_off,
              u32 key) noexcept {
  if (!count || count > max || !env.aligned_mapped(rows, static_cast<usize>(count) * stride))
    return 0;
  for (u32 i = 0; i < count; ++i) {
    const uptr row = rows + static_cast<usize>(i) * stride;
    if (env.read_or<u32>(row + key_off) == key)
      return row;
  }
  return 0;
}

bool actor_slot_matches(const GameEnv& env, uptr actor, uptr slot) noexcept {
  return env.aligned_mapped(slot, kLinkSlotSize) &&
         env.read_ptr(slot + kLinkSlotActor) == actor &&
         env.read_or<u32>(slot + kLinkSlotRuntimeId) == env.read_or<u32>(actor + off::kActorId);
}

uptr find_bucket(const GameEnv& env, uptr link, u32 key) noexcept {
  const uptr ai = link ? env.actor_comp(link, kBucketComponentsAi) : 0;
  if (!ai)
    return 0;
  return find_row(env, env.read_ptr(ai + kBucketAiBuckets), env.read_or<u32>(ai + kBucketAiBucketCount),
                  kBucketMaxBuckets, kBucketStride, 0, key);
}

uptr linked_actor(const GameEnv& env, uptr handle) noexcept {
  if (!env.aligned_mapped(handle, kLinkHandleSize))
    return 0;
  const u32 id = env.read_or<u32>(handle + kLinkRuntimeId, kLinkEmptyId);
  const uptr slot = env.read_ptr(handle + kLinkSlotPtr);
  if (id == kLinkEmptyId || !env.aligned_mapped(slot, kLinkSlotSize) ||
      env.read_or<u32>(slot + kLinkSlotRuntimeId) != id) {
    return 0;
  }
  const uptr actor = env.read_ptr(slot + kLinkSlotActor);
  if (!env.aligned_mapped(actor, kActorMappedSize))
    return 0;
  if (env.read_or<u32>(actor + off::kActorId) != id ||
      env.read_or<u32>(actor + off::kActorState) >= kActorMaxState) {
    return 0;
  }
  return actor;
}

// Record 0 of weapon bucket `b`; 0 if it has none or it is unmapped.
uptr bucket_record(const GameEnv& env, uptr b, bool write) noexcept {
  const uptr rec = (b && env.read_or<u32>(b + kBucketRecordCount)) ? env.read_ptr(b + kBucketRecords) : 0;
  return env.aligned_mapped(rec, kHookshotRecordSize, write) ? rec : 0;
}

uptr find_component(const GameEnv& env, uptr hook, std::array<uptr, kHookshotStates>& out_states) noexcept {
  const uptr c = env.actor_comp(hook, kCompSlot);
  if (!env.aligned_mapped(c, kCompSize, true) ||
      env.read_ptr(c + kCompOwner) != hook ||
      env.read_or<u32>(c + kCompType) != kCompExpectedType ||
      !env.vtable_off(c)) {
    return 0;
  }
  for (usize i = 0; i < kHookshotStates; ++i) {
    const uptr s = env.read_ptr(c + kCompStates + i * 8);
    if (!env.aligned_mapped(s, kStateSize[i], true) ||
        env.read_ptr(s + kStateOwner) != hook ||
        env.read_ptr(s + kStateComp) != c ||
        !env.vtable_off(s)) {
      return 0;
    }
    out_states[i] = s;
  }
  const u32 active = env.read_or<u32>(c + kCompActiveStateIdx, kLinkEmptyId);
  if (active >= kHookshotStates || env.read_ptr(c + kCompActiveStatePtr) != out_states[active])
    return 0;
  return c;
}

uptr find_hitcheck(const GameEnv& env, uptr hook) noexcept {
  if (!env.valid() || !env.build->hs_vt_hitcheck)
    return 0;
  const uptr table = env.actor_comp(hook, kQueryTableSlot);
  const uptr row = table ? find_row(env, env.read_ptr(table + kQueryTableRows),
                                    env.read_or<u32>(table + kQueryTableCount), kQueryMaxRows,
                                    kQueryRowStride, 0, kHitCheckKey)
                         : 0;
  if (!row)
    return 0;
  const uptr q = env.read_ptr(row + kQueryRowQueryPtr);
  return env.aligned_mapped(q, kQuerySize, true) && env.has_vtable(q, *env.build->hs_vt_hitcheck) ? q : 0;
}

bool hitcheck_is_empty(const GameEnv& env, uptr q) noexcept {
  if (!q || env.read_or<u16>(q + kQueryStatus, 1) != 0)
    return false;
  std::array<u8, kQueryResultSize> buf{};
  if (!env.read_bytes(q + kQueryResult, buf))
    return false;
  const auto want = empty_hit_result();
  return std::memcmp(buf.data(), want.data(), buf.size()) == 0;
}

uptr find_bullet(const GameEnv& env, uptr hook, uptr& out_body) noexcept {
  out_body = 0;
  if (!env.valid() || !env.build->hs_vt_bullet)
    return 0;
  const uptr root = env.follow(hook, {off::kActorComponents, kBulletPhysCompSlot, kBulletRootOffset}).value_or(0);
  const uptr table = root ? env.read_ptr(root + kBulletTablePtr) : 0;
  const uptr row = table ? find_row(env, env.read_ptr(table + kBulletTableRows),
                                    env.read_or<u32>(table + kBulletTableCount), kBulletMaxRows,
                                    kBulletRowStride, kBulletRowKey, kBulletKey)
                         : 0;
  if (!row)
    return 0;
  const uptr bullet = env.read_ptr(row);
  const uptr body = env.read_ptr(root + kBulletBodyPtr);
  const uptr contacts = bullet ? env.read_ptr(bullet + kBulletContactsPtr) : 0;
  if (!env.aligned_mapped(bullet, kBulletSize, true) ||
      !env.has_vtable(bullet, *env.build->hs_vt_bullet) ||
      !env.aligned_mapped(body, kBulletBodySize, true) || !env.vtable_off(body) ||
      !env.aligned_mapped(contacts, kBulletContactsSize, true)) {
    return 0;
  }
  out_body = body;
  return bullet;
}

bool capture_ref(const GameEnv& env, uptr handle, uptr link, uptr hook,
                 HookshotActorRef& out) noexcept {
  out = HookshotActorRef{};
  if (!env.aligned_mapped(handle, kLinkHandleSize))
    return false;
  out.flags = env.read_or<u16>(handle + kLinkFlags);
  if (env.read_or<u32>(handle + kLinkRuntimeId, kLinkEmptyId) == kLinkEmptyId)
    return true;
  const uptr a = linked_actor(env, handle);
  if (!a)
    return false;
  if (a == link) {
    out.kind = HookshotRefKind::Link;
  } else if (a == hook) {
    out.kind = HookshotRefKind::Hook;
  } else {
    out.instance_id = actor_instance_id(a).value_or(0);
    out.kind = out.instance_id ? HookshotRefKind::Banc : HookshotRefKind::Session;
    out.runtime_id = env.read_or<u32>(a + off::kActorId);
    if (!read_cstr_into(env, env.read_ptr(a + off::kActorName), out.name))
      return false;
  }
  return true;
}

// The one live actor named `ref.name` whose instance ID (Banc) or runtime ID (Session) matches
// `ref`; 0 if there is none, more than one, or >= 256 actors share the name.
uptr find_unique_actor(const GameEnv& env, const HookshotActorRef& ref) noexcept {
  if (!str_terminated(ref.name))
    return 0;
  const std::string_view want = cstr_view(ref.name.data(), ref.name.size());
  usize matched_name = 0;
  bool overflow = false;
  uptr found = 0;
  bool ambiguous = false;
  for_each_actor([&](const ActorInfo& info) noexcept {
    if (info.name.view() != want)
      return true;
    if (++matched_name >= 256u) {
      overflow = true;
      return false;
    }
    const uptr a = info.ptr;
    if (!env.aligned_mapped(a, kActorMappedSize) ||
        env.read_or<u32>(a + off::kActorState) >= kActorMaxState) {
      return true;
    }
    const bool ok = (ref.kind == HookshotRefKind::Banc)
                        ? (actor_instance_id(a).value_or(0) == ref.instance_id)
                        : (env.read_or<u32>(a + off::kActorId) == ref.runtime_id);
    if (!ok)
      return true;
    if (found) {
      ambiguous = true;
      found = 0;
      return false;
    }
    found = a;
    return true;
  });
  return (overflow || ambiguous) ? 0 : found;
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
    case HookshotRefKind::Session:
      if (!allow_session)
        return false;
      [[fallthrough]];
    case HookshotRefKind::Banc:
      out_actor = find_unique_actor(env, ref);
      break;
  }
  return out_actor && actor_slot_matches(env, out_actor, env.read_ptr(out_actor + off::kActorHandleEntry));
}

bool bind_actor_link(const GameEnv& env, uptr handle, uptr actor, u16 flags) noexcept {
  if (!env.valid() || !env.build->hs_actor_link_bind)
    return false;
  const bool res = call_game<bool(uptr, uptr, u32)>(env.main_base, *env.build->hs_actor_link_bind,
                                                    handle, actor, static_cast<u32>(flags));
  if (!actor)
    return env.read_or<u32>(handle + kLinkRuntimeId) == kLinkEmptyId;
  return res &&
         env.read_or<u32>(handle + kLinkRuntimeId) == env.read_or<u32>(actor + off::kActorId) &&
         env.read_ptr(handle + kLinkSlotPtr) == env.read_ptr(actor + off::kActorHandleEntry);
}

bool bullet_snapshot_valid(const GameEnv& env, const HookshotBulletSnapshot& b) noexcept {
  if (!b.vtable)
    return true;
  if (!env.build->hs_vt_bullet || b.vtable != *env.build->hs_vt_bullet || !b.body_vtable ||
      b.mode != kBulletModeHook) {
    return false;
  }
  const auto is_zero = [](Vec3 v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; };
  return all_finite(std::bit_cast<std::array<f32, 36>>(b.motion)) &&
         is_zero(b.motion.curr.ang_vel) && is_zero(b.motion.prev.ang_vel);
}

bool snapshot_valid(const GameEnv& env, const HookshotRecordSnapshot& snap) noexcept {
  if (snap.version != kHookshotSnapshotVersion)
    return false;
  if (snap.key != kLongshotKey && snap.key != kHookshotKey)
    return false;
  if (!str_terminated(snap.bone))
    return false;
  if (!snap.have_hook)
    return true;

  const auto& comp = snap.component;
  if (!comp.vtable || comp.flags.current_state >= kHookshotStates || !str_terminated(comp.cached_bone))
    return false;
  if (!all_finite(std::span<const f32>(&comp.pos.x, 3)) || !all_finite(comp.rot))
    return false;
  return bullet_snapshot_valid(env, snap.bullet);
}

bool apply_bone_ptr(const GameEnv& env, uptr ptr_addr, const std::array<char, kHookshotBoneMax>& bone,
                    std::array<char, kHookshotBoneMax>& slot) noexcept {
  const std::string_view want = cstr_view(bone.data(), bone.size());
  const auto existing = env.read_cstr<kHookshotBoneMax>(env.read_ptr(ptr_addr));
  if (existing && existing->view() == want)
    return true;
  copy_to_array(slot, want);
  return env.mem->write<uptr>(ptr_addr, reinterpret_cast<uptr>(slot.data())).has_value();
}

bool restore_bullet(const GameEnv& env, uptr bullet, uptr body,
                    const HookshotBulletSnapshot& snap) noexcept {
  const auto& b = *env.build;
  const auto set = [&](u32 fn, const f32* v) noexcept {
    call_game<void(uptr, const f32*)>(env.main_base, fn, bullet, v);
  };
  const auto& curr = snap.motion.curr;
  set(*b.hs_bullet_set_pos, &curr.pos.x);
  set(*b.hs_bullet_set_rot, curr.rot.data());
  set(*b.hs_bullet_set_vel, &curr.vel.x);
  set(*b.hs_bullet_set_ang_vel, &curr.ang_vel.x);
  if (!env.write_bytes(bullet + kBulletPrevMotion, bytes_of(snap.motion.prev)))
    return false;

  call_game<void(uptr, bool)>(env.main_base, b.cct_force_no_hit, body, snap.body_suppressed);
  if (snap.enabled)
    call_game<void(uptr)>(env.main_base, *b.hs_bullet_enable, bullet);

  HookshotBulletMotion actual{};
  if (!env.read_bytes(bullet + kBulletCurrMotion, bytes_of(actual)))
    return false;
  if (std::memcmp(&actual, &snap.motion, sizeof(actual)) != 0)
    return false;
  const bool actual_enabled = (env.read_or<u32>(bullet + kBulletEnabledFlags) & 1u) != 0;
  return actual_enabled == snap.enabled && phive_body_no_hit(env, body) == snap.body_suppressed;
}

bool capture_bullet(const GameEnv& env, const HookshotHandle& h, HookshotBulletSnapshot& out) noexcept {
  if (!h.bullet || !h.body)
    return true;
  const u32 flags = env.read_or<u32>(h.bullet + kBulletEnabledFlags);
  if ((flags & ~1u) != 0)
    return false;
  out.vtable = env.vtable_off(h.bullet);
  out.body_vtable = env.vtable_off(h.body);
  out.mode = env.read_or<u32>(h.bullet + kBulletMode);
  out.enabled = (flags & 1u) != 0;
  out.body_suppressed = phive_body_no_hit(env, h.body);
  return env.read_bytes(h.bullet + kBulletCurrMotion, bytes_of(out.motion));
}

bool capture_query(const GameEnv& env, uptr query, HookshotQuerySnapshot& out) noexcept {
  if (!query || !hitcheck_is_empty(env, query))
    return true;
  out.empty_vtable = env.vtable_off(query);
  return env.read_bytes(query + kQueryOrigin, bytes_of(out.origin)) &&
         env.read_bytes(query + kQueryDirection, bytes_of(out.direction));
}

bool capture_component(const GameEnv& env, const HookshotHandle& h,
                       HookshotComponentSnapshot& out, HookshotActorRef& out_hit) noexcept {
  const uptr cached = h.comp + kCompCachedRecord;
  if (!rw_slices<false>(env, cached, out.cached_record, kRecordSlices) ||
      !read_cstr_into(env, env.read_ptr(cached + kRecBone), out.cached_bone) ||
      !capture_ref(env, cached + kRecHookLink, h.link, h.hook, out.cached_hook) ||
      !capture_ref(env, cached + kRecAttachLink, h.link, h.hook, out.cached_attachment)) {
    return false;
  }

  for (const auto& f : comp_fields(out)) {
    if (!env.read_bytes(h.comp + f.off, f.bytes))
      return false;
  }
  if (!env.read_bytes(h.hook + off::kActorPos, bytes_of(out.pos)) ||
      !env.read_bytes(h.hook + off::kActorRot, bytes_of(out.rot))) {
    return false;
  }

  out.vtable = env.vtable_off(h.comp);
  for (usize i = 0; i < kHookshotStates; ++i) {
    out.states[i].vtable = env.vtable_off(h.states[i]);
    if (!rw_slices<false>(env, h.states[i], out.states[i].data, state_slices(i)))
      return false;
  }
  return capture_ref(env, h.states[kStateFlightIndex] + kStateFlightHitLink, h.link, h.hook, out_hit);
}

struct ResolvedRefs {
  uptr attachment = 0;
  uptr hit = 0;
  uptr cached_hook = 0;
  uptr cached_attachment = 0;
};

Result<void, HookshotError> preflight_targets(const GameEnv& env, const HookshotHandle& h,
                                              const HookshotRecordSnapshot& snap) noexcept {
  if (!snap.have_hook)
    return {};
  if (!h.hook)
    return Err(HookshotError::InvalidHook);
  if (!env.has_vtable(h.comp, snap.component.vtable))
    return Err(HookshotError::InvalidComponent);
  for (usize i = 0; i < kHookshotStates; ++i) {
    if (!env.has_vtable(h.states[i], snap.component.states[i].vtable))
      return Err(HookshotError::InvalidComponent);
  }
  if (snap.bullet.vtable) {
    if (!h.bullet || !h.body || !env.has_vtable(h.bullet, snap.bullet.vtable) ||
        !env.has_vtable(h.body, snap.bullet.body_vtable) ||
        env.read_or<u32>(h.bullet + kBulletMode) != snap.bullet.mode ||
        (env.read_or<u32>(h.bullet + kBulletEnabledFlags) & ~1u) != 0) {
      return Err(HookshotError::InvalidBullet);
    }
  }
  if (snap.query.empty_vtable) {
    if (!h.query || !env.has_vtable(h.query, snap.query.empty_vtable))
      return Err(HookshotError::InvalidQuery);
  }
  return {};
}

Result<ResolvedRefs, HookshotError> resolve_all_refs(const GameEnv& env, const HookshotHandle& h,
                                                     const HookshotRecordSnapshot& snap,
                                                     bool allow_session) noexcept {
  ResolvedRefs refs{};
  const auto res = [&](const HookshotActorRef& r, uptr& out) {
    return resolve_ref(env, r, h.link, h.hook, allow_session, out);
  };
  if (!res(snap.attachment, refs.attachment) || !res(snap.hit, refs.hit) ||
      (snap.have_hook && (!res(snap.component.cached_hook, refs.cached_hook) ||
                          !res(snap.component.cached_attachment, refs.cached_attachment)))) {
    return Err(HookshotError::UnresolvedRef);
  }
  return refs;
}

bool commit_query(const GameEnv& env, uptr query, const HookshotQuerySnapshot& q) noexcept {
  const auto zero_res = empty_hit_result();
  return env.write_bytes(query + kQueryOrigin, bytes_of(q.origin)) &&
         env.write_bytes(query + kQueryDirection, bytes_of(q.direction)) &&
         env.write_bytes(query + kQueryResult, zero_res) &&
         env.mem->write<u16>(query + kQueryStatus, 0u).has_value();
}

Result<void, HookshotError> commit_hook_state(const GameEnv& env, const HookshotHandle& h,
                                              const HookshotRecordSnapshot& snap,
                                              const ResolvedRefs& refs, usize bslot) noexcept {
  const auto& comp = snap.component;
  if (!bind_actor_link(env, h.states[kStateFlightIndex] + kStateFlightHitLink, refs.hit,
                       snap.hit.flags)) {
    return Err(HookshotError::BindFailed);
  }

  if (snap.bullet.vtable)
    call_game<void(uptr)>(env.main_base, *env.build->hs_bullet_disable, h.bullet);

  const uptr cached = h.comp + kCompCachedRecord;
  if (!bind_actor_link(env, cached + kRecHookLink, refs.cached_hook, comp.cached_hook.flags) ||
      !bind_actor_link(env, cached + kRecAttachLink, refs.cached_attachment,
                       comp.cached_attachment.flags)) {
    return Err(HookshotError::BindFailed);
  }

  const uptr phys = env.actor_comp(h.hook, kBulletPhysCompSlot);
  if (!env.aligned_mapped(phys, kBulletPhysCompSize) ||
      !call_game<bool(uptr, const f32*, const f32*, bool)>(
          env.main_base, env.build->actor_force_set_pos, phys, &comp.pos.x, comp.rot.data(), true)) {
    return Err(HookshotError::MoveFailed);
  }

  for (usize i = 0; i < kHookshotStates; ++i) {
    if (!rw_slices<true>(env, h.states[i], comp.states[i].data, state_slices(i)))
      return Err(HookshotError::InvalidComponent);
  }

  if (!apply_bone_ptr(env, cached + kRecBone, comp.cached_bone, g_restored_cached_bone[bslot]) ||
      !rw_slices<true>(env, cached, comp.cached_record, kRecordSlices)) {
    return Err(HookshotError::InvalidComponent);
  }
  for (const auto& f : comp_fields(comp)) {
    if (!env.write_bytes(h.comp + f.off, f.bytes))
      return Err(HookshotError::InvalidComponent);
  }
  if (!env.mem->write<uptr>(h.comp + kCompActiveStatePtr, h.states[comp.flags.current_state]).has_value())
    return Err(HookshotError::InvalidComponent);

  if (snap.query.empty_vtable && !commit_query(env, h.query, snap.query))
    return Err(HookshotError::InvalidQuery);
  return {};
}

bool commit_record_state(const GameEnv& env, const HookshotHandle& h,
                         const HookshotRecordSnapshot& snap, usize bslot) noexcept {
  return apply_bone_ptr(env, h.rec + kRecBone, snap.bone, g_restored_bone[bslot]) &&
         rw_slices<true>(env, h.rec, snap.record, kRecordSlices) &&
         env.write_bytes(h.bucket + kBucketTail, snap.bucket);
}

constexpr std::array<std::string_view, 13> kErrorStr = {
    "unsupported game version",    // Unsupported
    "Link not loaded",             // NoLink
    "no hookshot record",          // NoRecord
    "hookshot shot in progress",   // ActiveShot
    "invalid snapshot",            // InvalidSnapshot
    "no Shootable_Hook actor",     // InvalidHook
    "invalid ShootableComponent",  // InvalidComponent
    "invalid Bullet controller",   // InvalidBullet
    "invalid HitCheck query",      // InvalidQuery
    "unresolved actor reference",  // UnresolvedRef
    "actor link bind failed",      // BindFailed
    "actor move failed",           // MoveFailed
    "bullet restore failed",       // BulletFailed
};
static_assert(kErrorStr.size() == static_cast<usize>(HookshotError::BulletFailed) + 1);

}  // namespace

std::string_view hookshot_error_str(HookshotError e) noexcept {
  const auto i = static_cast<usize>(e);
  return i < kErrorStr.size() ? kErrorStr[i] : "unknown error";
}

uptr hookshot_weapon_record(const GameEnv& env, u32 key) noexcept {
  return env ? bucket_record(env, find_bucket(env, link_actor(), key), false) : 0;
}

bool hookshot_apply_supported(const GameEnv& env) noexcept {
  if (!env.valid())
    return false;
  const auto& b = *env.build;
  return b.hs_actor_link_bind && b.hs_vt_hitcheck && b.hs_vt_bullet && b.hs_bullet_enable &&
         b.hs_bullet_disable && b.hs_bullet_set_pos && b.hs_bullet_set_rot &&
         b.hs_bullet_set_vel && b.hs_bullet_set_ang_vel;
}

std::optional<HookshotHandle> resolve_hookshot(const GameEnv& env, u32 key) noexcept {
  if (!env.valid())
    return std::nullopt;
  HookshotHandle h{};
  h.link = link_actor();
  h.bucket = find_bucket(env, h.link, key);
  h.rec = bucket_record(env, h.bucket, true);
  if (!h.rec)
    return std::nullopt;
  h.key = key;
  h.shot_active = env.read_or<u8>(h.rec + hsoff::kRecActive) != 0;
  h.hook = linked_actor(env, h.rec + kRecHookLink);
  if (h.hook) {
    const auto name = env.read_cstr<32>(env.read_ptr(h.hook + off::kActorName));
    if (!name || name->view() != "Shootable_Hook")
      return std::nullopt;
    h.comp = find_component(env, h.hook, h.states);
    if (!h.comp)
      return std::nullopt;
    h.bullet = find_bullet(env, h.hook, h.body);
    h.query = find_hitcheck(env, h.hook);
  }
  return h;
}

std::optional<HookshotRecordSnapshot> capture_hookshot(const GameEnv& env, const HookshotHandle& h) noexcept {
  HookshotRecordSnapshot r{};
  r.version = kHookshotSnapshotVersion;
  r.key = h.key;

  if (!env.read_bytes(h.bucket + kBucketTail, r.bucket) ||
      !rw_slices<false>(env, h.rec, r.record, kRecordSlices) ||
      !read_cstr_into(env, env.read_ptr(h.rec + kRecBone), r.bone) ||
      !capture_ref(env, h.rec + kRecAttachLink, h.link, h.hook, r.attachment)) {
    return std::nullopt;
  }

  if (!h.hook) {
    if (env.read_or<u32>(h.rec + kRecHookLink + kLinkRuntimeId) != kLinkEmptyId)
      return std::nullopt;
    return r;
  }

  r.have_hook = true;
  if (!capture_bullet(env, h, r.bullet) ||
      !capture_query(env, h.query, r.query) ||
      !capture_component(env, h, r.component, r.hit)) {
    return std::nullopt;
  }
  if (!snapshot_valid(env, r))
    return std::nullopt;
  return r;
}

Result<void, HookshotError> apply_hookshot(const GameEnv& env, const HookshotHandle& h,
                                           const HookshotRecordSnapshot& snap,
                                           bool allow_session_refs) noexcept {
  if (!hookshot_apply_supported(env))
    return Err(HookshotError::Unsupported);
  if (!snapshot_valid(env, snap))
    return Err(HookshotError::InvalidSnapshot);

  GZ_TRY_VOID(preflight_targets(env, h, snap));
  GZ_TRY(refs, resolve_all_refs(env, h, snap, allow_session_refs));

  if (!bind_actor_link(env, h.rec + kRecAttachLink, refs.attachment, snap.attachment.flags))
    return Err(HookshotError::BindFailed);

  const usize bslot = (snap.key == kLongshotKey) ? 0u : 1u;
  if (snap.have_hook)
    GZ_TRY_VOID(commit_hook_state(env, h, snap, refs, bslot));

  if (!commit_record_state(env, h, snap, bslot))
    return Err(HookshotError::NoRecord);

  if (snap.have_hook && snap.bullet.vtable && !restore_bullet(env, h.bullet, h.body, snap.bullet))
    return Err(HookshotError::BulletFailed);
  return {};
}

namespace {

// Turns a captured snapshot into a stored idle (state 0) HSS state at world position `pos`.
void make_synthetic_hookshot(HookshotRecordSnapshot& snap, Vec3 pos, Vec3 link_pos) noexcept {
  auto& comp = snap.component;
  comp.pos = pos;
  comp.rot = kIdentity3x3;

  put_at<kBucketTailField>(snap.bucket, 0u);

  Vec3 dir = pos - link_pos;
  const f32 len_sq = dir.len_sq();
  dir = (len_sq > 1e-6f) ? dir * (0.25f / fast_sqrtf(len_sq)) : Vec3{0.0f, 0.0f, 0.25f};

  put_at<kRecMode>(snap.record, 2u);
  put_at<kRecDir>(snap.record, dir);
  put_at<hsoff::kRecStart>(snap.record, link_pos);
  put_at<hsoff::kRecTarget>(snap.record, pos);
  put_at<kRecPhase>(snap.record, 2u);
  put_at<kRecFlagCC>(snap.record, 1u);
  put_at<kRecFlagD0>(snap.record, 1u);
  put_at<kRecFlagD4>(snap.record, 1u);
  const std::pair<usize, u8> rec_bytes[] = {
      {hsoff::kRecActive, 0u}, {kRecFlags, 0x6Au},   {kRecFlagDA, 1u},   {hsoff::kRecState, 0u},
      {kRecRequest, 0u},       {hsoff::kRecReady, 0u}, {kRecFlagF4, 0x07u},
  };
  for (const auto& [off, val] : rec_bytes)
    snap.record[off] = val;

  std::copy_n(snap.record.begin() + kRecScalarBlock, kRecScalarBlockLen,
              comp.cached_record.begin() + kRecScalarBlock);
  comp.cached_record[kRecFlags] = 0x2Au;
  comp.cached_record[kRecFlagDA] = 0u;
  comp.cached_record[hsoff::kRecReady] = 1u;
  comp.cached_bone = snap.bone;
  comp.cached_hook.kind = HookshotRefKind::Hook;
  comp.cached_attachment = snap.attachment;

  comp.flags = {.mode = 3u, .current_state = 0u, .flag = 1u};
  comp.tail[0] = 0x0Eu;
  comp.tail[2] = 0x01u;

  put_at<kStateIdleTimer>(comp.states[0].data, 1.0f);
  comp.states[0].data[kStateIdleFlag] = 0u;
  put_at<kStateReadyTimer>(comp.states[1].data, 1.0f);
  snap.hit = HookshotActorRef{};

  snap.query.origin = pos;
  snap.query.direction = {0.0f, 0.0f, 1.0f};

  snap.bullet.enabled = true;
  snap.bullet.body_suppressed = true;
  const HookshotBulletPose idle{.pos = pos, .rot = comp.rot};
  snap.bullet.motion = {idle, idle};

  snap.tracked_storage = true;
}

}  // namespace

Result<u32, HookshotError> set_hookshot_storage_at(const GameEnv& env, Vec3 pos) noexcept {
  if (!hookshot_apply_supported(env))
    return Err(HookshotError::Unsupported);
  const std::array<u32, 2> order = (pouch_stock("Item_Longshot") > 0)
                                       ? std::array<u32, 2>{kLongshotKey, kHookshotKey}
                                       : std::array<u32, 2>{kHookshotKey, kLongshotKey};
  std::optional<HookshotHandle> h;
  for (u32 key : order) {
    if (auto cand = resolve_hookshot(env, key); cand && cand->hook) {
      h = cand;
      break;
    }
  }
  if (!h)
    return Err(link_actor() ? HookshotError::NoRecord : HookshotError::NoLink);
  if (h->shot_active)
    return Err(HookshotError::ActiveShot);
  if (!h->bullet || !h->body)
    return Err(HookshotError::InvalidBullet);

  auto snap = capture_hookshot(env, *h);
  if (!snap)
    return Err(HookshotError::InvalidComponent);

  const Vec3 link_pos = env.read_or<Vec3>(h->link + off::kActorPos, pos);
  make_synthetic_hookshot(*snap, pos, link_pos);
  if (h->query && snap->query.empty_vtable == 0)
    snap->query.empty_vtable = env.vtable_off(h->query);

  GZ_TRY_VOID(apply_hookshot(env, *h, *snap, true));

  platform::log_printf("hs storage: set %08x at %.2f, %.2f, %.2f", h->key, pos.x, pos.y, pos.z);
  return h->key;
}

}  // namespace gz::game
