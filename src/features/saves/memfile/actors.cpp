#include "features/saves/memfile/memfile.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

#include "core/math.hpp"
#include "core/string.hpp"
#include "features/saves/memfile/actor_util.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/offsets.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace memfile_detail {

namespace {

// Blackboard typed tables inside [AIControllerBase + 0x1F8] and the actor Blackboard
// [[comps + 0] + 0x10]. Each table's name count/pointer sit at count_off - 0x10 / - 0x08.
struct BbTableDesc {
  u16 count_off;
  u16 ptr_off;
  u16 elem_size;
  bool is_float;
};

constexpr usize kBbTablesN = 5;
constexpr std::array<BbTableDesc, kBbTablesN> kBbTables = {{
    {0x0A8u, 0x0B0u, 4u, false},   // S32
    {0x120u, 0x128u, 4u, true},    // F32
    {0x198u, 0x1A0u, 1u, false},   // Bool
    {0x210u, 0x218u, 12u, true},   // Vec3f
    {0x558u, 0x560u, 4u, false},   // U32
}};

}  // namespace

uptr comp_at(platform::IMemory& mem, uptr actor, u32 comp_off, usize len, MemPerm perm) noexcept {
  const uptr comps = ptr_to(mem, actor + game::off::kActorComponents, comp_off + 8u, MemPerm::Read);
  return comps ? ptr_to(mem, comps + comp_off, len, perm) : 0;
}

bool actor_mapped(platform::IMemory& mem, uptr actor) noexcept {
  return actor && (actor & 7u) == 0 && mem.is_mapped(actor, kActorPreActor + 8u, MemPerm::Read);
}

u32 actor_state(platform::IMemory& mem, uptr actor) noexcept {
  return mem.read<u32>(actor + game::kActorStateOff).value_or(game::kActorStateDead);
}

bool actor_name(platform::IMemory& mem, uptr actor, FixedString<64>& out) noexcept {
  const uptr p = mem.read_ptr(actor + game::kActorNamePtr).value_or(0);
  if (!p || !mem.is_mapped(p, 16, MemPerm::Read))
    return false;
  out = game::read_guest_cstr<64>(mem, p).value_or(FixedString<64>{});
  return !out.empty();
}

u32 fnv1a_str(std::string_view s) noexcept {
  u32 h = 2166136261u;
  const usize n = s.size() < 64u ? s.size() : 64u;
  for (usize i = 0; i < n; ++i)
    h = (h ^ static_cast<u8>(s[i])) * 16777619u;
  return h;
}

bool starts_ci(std::string_view s, std::string_view prefix) noexcept {
  if (s.size() < prefix.size())
    return false;
  for (usize i = 0; i < prefix.size(); ++i) {
    char a = s[i], b = prefix[i];
    if (a >= 'A' && a <= 'Z')
      a = static_cast<char>(a + 32);
    if (b >= 'A' && b <= 'Z')
      b = static_cast<char>(b + 32);
    if (a != b)
      return false;
  }
  return true;
}

bool finite_vec3(const std::array<f32, 3>& v) noexcept {
  for (f32 f : v) {
    if (!(f > -100000.0f && f < 100000.0f))
      return false;
  }
  return true;
}

bool finite_mat33(const std::array<f32, 9>& m) noexcept {
  for (f32 f : m) {
    if (!(f > -10.0f && f < 10.0f))
      return false;
  }
  return true;
}

uptr actor_ai_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  const uptr ai = comp_at(mem, actor, kCompAi, 0x30u, MemPerm::Read);
  const uptr ctrl_set = ai ? aptr(mem, ai + 0x28u) : 0;
  const u32 set_cnt = ctrl_set ? mem.read<u32>(ctrl_set).value_or(0) : 0;
  if (set_cnt == 0 || set_cnt > 32u)
    return 0;
  const uptr set_arr = ptr_to(mem, ctrl_set + 0x08u, set_cnt * 8u, MemPerm::Read);
  if (!set_arr)
    return 0;
  for (u32 i = 0; i < set_cnt; ++i) {
    const uptr entry = aptr(mem, set_arr + i * 8u);
    const uptr ctrl = entry ? ptr_to(mem, entry + 0x18u, 0x200u, MemPerm::Read) : 0;
    if (!ctrl || mem.read_ptr(ctrl + 0x1F0u).value_or(0) != actor)
      continue;
    if (const uptr bb = ptr_to(mem, ctrl + 0x1F8u, kBbStructLen, MemPerm::ReadWrite))
      return bb;
  }
  return 0;
}

uptr actor_own_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  const uptr bb_comp = comp_at(mem, actor, kCompOwnBb, 0x18u, MemPerm::Read);
  return bb_comp ? ptr_to(mem, bb_comp + 0x10u, kBbStructLen, MemPerm::ReadWrite) : 0;
}

uptr actor_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  const uptr bb = actor_ai_blackboard(mem, actor);
  return bb ? bb : actor_own_blackboard(mem, actor);
}

uptr actor_bsa_comp(platform::IMemory& mem, uptr actor) noexcept {
  return comp_at(mem, actor, kCompBsa, 0x200u, MemPerm::Read);
}

uptr actor_physics_comp(platform::IMemory& mem, uptr actor) noexcept {
  return comp_at(mem, actor, kCompPhysics, 0x40u, MemPerm::Read);
}

bool bb_find_named(platform::IMemory& mem, uptr bb, int table_idx, std::string_view name,
                   uptr& val_addr, bool write) noexcept {
  if (!bb || table_idx < 0 || table_idx >= static_cast<int>(kBbTablesN) || name.empty() ||
      name.size() >= 64u)
    return false;
  const auto& t = kBbTables[static_cast<usize>(table_idx)];
  const u32 n_names = mem.read<u32>(bb + t.count_off - 0x10u).value_or(0);
  const u32 n_vals = mem.read<u32>(bb + t.count_off).value_or(0);
  if (n_names == 0 || n_names > kBbTableMax || n_vals < n_names)
    return false;
  const uptr names = ptr_to(mem, bb + t.count_off - 0x08u, n_names * 8u, MemPerm::Read);
  const uptr vals = mem.read_ptr(bb + t.ptr_off).value_or(0);
  const auto perm = write ? MemPerm::ReadWrite : MemPerm::Read;
  if (!names || !vals || !mem.is_mapped(vals, n_names * t.elem_size, perm))
    return false;
  std::array<char, 64> buf{};
  const usize len = name.size() + 1u;
  for (u32 i = 0; i < n_names; ++i) {
    const uptr s = mem.read_ptr(names + i * 8u).value_or(0);
    if (!s || !mem.read_bytes(s, {reinterpret_cast<u8*>(buf.data()), len}))
      continue;
    if (buf[name.size()] == '\0' && std::string_view(buf.data(), name.size()) == name) {
      val_addr = vals + static_cast<uptr>(i) * t.elem_size;
      return true;
    }
  }
  return false;
}

bool bb_read_s32(platform::IMemory& mem, uptr bb, std::string_view name, i32& out) noexcept {
  uptr p = 0;
  if (!bb_find_named(mem, bb, kBbS32, name, p, false))
    return false;
  out = mem.read<i32>(p).value_or(out);
  return true;
}

bool bb_write_s32(platform::IMemory& mem, uptr bb, std::string_view name, i32 val) noexcept {
  uptr p = 0;
  return bb_find_named(mem, bb, kBbS32, name, p, true) && mem.write<i32>(p, val).has_value();
}

bool bb_read_bool(platform::IMemory& mem, uptr bb, std::string_view name, u8& out) noexcept {
  uptr p = 0;
  if (!bb_find_named(mem, bb, kBbBool, name, p, false))
    return false;
  out = mem.read<u8>(p).value_or(0) ? 1u : 0u;
  return true;
}

bool bb_write_bool(platform::IMemory& mem, uptr bb, std::string_view name, u8 val) noexcept {
  uptr p = 0;
  return bb_find_named(mem, bb, kBbBool, name, p, true) &&
         mem.write<u8>(p, val ? 1u : 0u).has_value();
}

int bsa_request_verb(const game::GameEnv& env, uptr bsa, u32 verb, u32 slot, u16 flags) noexcept {
  if (!bsa)
    return -1;
  auto& mem = *env.mem;
  // Clear the slot's "already requested this frame" bit so a request sent after the scheduler ran
  // isn't dropped.
  if (slot <= 4u) {
    if (const uptr slot_obj = ptr_to(mem, bsa + kBsaActionSlots + slot * 8u, kBsaSlotFlags + 1u,
                                     MemPerm::ReadWrite)) {
      const u8 f = mem.read<u8>(slot_obj + kBsaSlotFlags).value_or(0);
      (void)mem.write<u8>(slot_obj + kBsaSlotFlags, static_cast<u8>(f & ~2u));
    }
  }
  alignas(8) std::array<u8, 0x60> req{};
  const auto put32 = [&](usize off, u32 v) noexcept { std::memcpy(req.data() + off, &v, 4); };
  for (const usize off : {0x00u, 0x0Cu, 0x18u, 0x2Cu, 0x30u})
    put32(off, 0x7FC00000u);
  put32(0x24, 4u);
  put32(0x28, 0x11Au);
  put32(0x34, 0x10u);
  put32(0x48, slot);
  put32(0x4C, verb);
  std::memcpy(req.data() + 0x50, &flags, 2);
  return game::call_game<int(uptr, const void*, bool)>(env.main_base, env.build->bsa_set_action_verb,
                                                       bsa, req.data(), true);
}

void actor_apply_transform(const game::GameEnv& env, uptr actor, const std::array<f32, 3>& pos,
                           const std::array<f32, 9>& rot) noexcept {
  if (!finite_vec3(pos))
    return;
  auto& mem = *env.mem;
  const bool ok_rot = finite_mat33(rot);
  bool phys_ok = false;
  if (const uptr phys = actor_physics_comp(mem, actor)) {
    std::array<f32, 9> nan_rot{};
    nan_rot.fill(__builtin_nanf(""));
    phys_ok = game::call_game<bool(uptr, const f32*, const f32*, bool)>(
        env.main_base, env.build->actor_force_set_pos, phys, pos.data(),
        ok_rot ? rot.data() : nan_rot.data(), true);
  }
  if (!phys_ok) {
    if (mem.is_mapped(actor + kActorForcePos, 12, MemPerm::ReadWrite))
      (void)write_pod(mem, actor + kActorForcePos, pos);
    if (auto f = mem.read<u32>(actor + kActorFlags); f && mem.is_mapped(actor + kActorFlags, 4, MemPerm::ReadWrite))
      (void)mem.write<u32>(actor + kActorFlags, *f & ~0x8000u);
  }
  if (mem.is_mapped(actor + kActorPos, 12, MemPerm::ReadWrite))
    (void)write_pod(mem, actor + kActorPos, pos);
  if (ok_rot && mem.is_mapped(actor + kActorRot, 36, MemPerm::ReadWrite))
    (void)write_pod(mem, actor + kActorRot, rot);
}

}  // namespace memfile_detail

using namespace memfile_detail;

namespace {

constexpr u32 kLifeCur = 0x1C10u;
constexpr u32 kLifeMax = 0x1C18u;
constexpr u32 kParamVal = 0x08u;

constexpr u32 kLifterTargetLink = 0x1B0u;
constexpr u32 kLifterState = 0x2B0u;
constexpr u32 kPlayerLiftFlags = 0xE40u;

constexpr u32 kHeldFindFrames = 45u;
constexpr u32 kHeldSettleFrames = 2u;
constexpr u32 kHeldSpawnTimeout = 120u;
constexpr i32 kHeldReapplyBb = 4;
constexpr i32 kHeldWatchFrames = 120;
constexpr usize kHeldSpawnedMax = 8;

constexpr f32 kActorDeadRadius = 30.0f;

// Actor tracking priority: 2 = Enemy/Npc (kept first), 1 = Animal/Horse/Cucco or an Obj/DgnObj/
// Gimmick with life or already dead, 0 = not tracked.
int actor_track_priority(std::string_view name, bool has_life, u32 state) noexcept {
  if (name.starts_with("Enemy_") || name.starts_with("Npc_"))
    return 2;
  if (name.starts_with("Animal_") || name.starts_with("Horse") || name.starts_with("Epona") ||
      name.starts_with("Cucco"))
    return 1;
  if ((name.starts_with("Obj_") || name.starts_with("DgnObj_") || name.starts_with("Gimmick_")) &&
      (has_life || state >= game::kActorStateDead))
    return 1;
  return 0;
}

// The current/max life values of an actor's life component, when both params' vtables are in main.
bool actor_life_ptrs(const game::GameEnv& env, uptr actor, uptr& cur_out, uptr& max_out,
                     bool write) noexcept {
  auto& mem = *env.mem;
  const uptr life = comp_at(mem, actor, kCompLife, kLifeMax + 8u, MemPerm::Read);
  if (!life)
    return false;
  const auto perm = write ? MemPerm::ReadWrite : MemPerm::Read;
  const uptr cur = ptr_to(mem, life + kLifeCur, kParamVal + 4u, perm);
  const uptr top = ptr_to(mem, life + kLifeMax, kParamVal + 4u, MemPerm::Read);
  if (!cur || !top)
    return false;
  const uptr vt_cur = mem.read_ptr(cur).value_or(0);
  const uptr vt_top = mem.read_ptr(top).value_or(0);
  if (vt_cur < env.main_base || vt_cur - env.main_base >= kMainVtableMax ||
      vt_top < env.main_base || vt_top - env.main_base >= kMainVtableMax)
    return false;
  cur_out = cur + kParamVal;
  max_out = top + kParamVal;
  return true;
}

// Writes `want` clamped to [0, max] as the actor's current life.
bool set_actor_life(const game::GameEnv& env, uptr actor, i32 want) noexcept {
  uptr cur = 0, top = 0;
  if (!actor_life_ptrs(env, actor, cur, top, true))
    return false;
  const i32 mx = env.mem->read<i32>(top).value_or(0);
  if (want < 0)
    want = 0;
  if (mx > 0 && want > mx)
    want = mx;
  if (env.mem->read<i32>(cur).value_or(want) == want)
    return false;
  return env.mem->write<i32>(cur, want).has_value();
}

bool restore_bb_entry(const MemfileSlot& st, const MemfileActor& e, uptr bb) noexcept {
  if ((e.flags & kActorFBb) == 0 || !st.actor_bb || e.bb_len < kBbTablesN * sizeof(u16) ||
      e.bb_off > st.actor_bb.size() || e.bb_len > st.actor_bb.size() - e.bb_off)
    return false;
  return restore_bb_blob(bb, {st.actor_bb.data() + e.bb_off, e.bb_len});
}

void request_delete(const game::GameEnv& env, uptr actor) noexcept {
  game::call_game<void(uptr, u32)>(env.main_base, env.build->actor_delete, actor, u32{0});
}

// --- held actor ---------------------------------------------------------------------------------

uptr link_lifter_comp(platform::IMemory& mem, uptr link) noexcept {
  return link ? comp_at(mem, link, kCompLifter, kLifterState + 4u, MemPerm::Read) : 0;
}

uptr actor_liftable_comp(platform::IMemory& mem, uptr actor) noexcept {
  return actor ? comp_at(mem, actor, kCompLiftable, 0x280u, MemPerm::Read) : 0;
}

// The actor Link's lifter holds (state 2 or 3), when it is alive.
uptr lifter_held_actor(platform::IMemory& mem, uptr lifter) noexcept {
  if (!lifter)
    return 0;
  const u32 st = mem.read<u32>(lifter + kLifterState).value_or(0);
  if ((st & ~1u) != 2u)
    return 0;
  const uptr target = game::actor_from_handle(lifter + kLifterTargetLink);
  if (!actor_mapped(mem, target) || actor_state(mem, target) >= game::kActorStateDead)
    return 0;
  return target;
}

struct HeldRestore {
  bool active = false;
  u32 frames = 0;
  uptr target = 0;
  uptr spawn_handle = 0;
  u32 settle = 0;
  bool spawn_tried = false;
};

struct PostLoadJobs {
  uptr held_reapply_actor = 0;
  i32 held_reapply_frames = 0;
  usize held_reapply_slot = 0;
  std::array<uptr, kHeldSpawnedMax> spawned{};
  usize spawned_count = 0;
  std::array<u8, kMemfileActorsMax> bb_done{};
  uptr held_watch_actor = 0;
  i32 held_watch_frames = 0;
  u32 held_watch_lstate = 0;
  u32 held_watch_astate = 0;
  u32 held_watch_verb = 0;
};

constinit HeldRestore g_held{};
constinit PostLoadJobs g_jobs{};

// Logs lifter state, held actor state, verb, alpha and position changes of the bound held actor.
void step_held_watch(platform::IMemory& mem, uptr link) noexcept {
  if (g_jobs.held_watch_frames <= 0 || !g_jobs.held_watch_actor)
    return;
  --g_jobs.held_watch_frames;
  const uptr a = g_jobs.held_watch_actor;
  const int f = kHeldWatchFrames - g_jobs.held_watch_frames;
  const uptr lifter = link_lifter_comp(mem, link);
  const u32 lst = lifter ? mem.read<u32>(lifter + kLifterState).value_or(99u) : 99u;
  const bool mapped = actor_mapped(mem, a);
  const u32 ast = mapped ? actor_state(mem, a) : 99u;
  const u32 verb = mapped ? actor_cur_verb(mem, a) : 0u;
  if (lst != g_jobs.held_watch_lstate || ast != g_jobs.held_watch_astate || verb != g_jobs.held_watch_verb) {
    std::array<f32, 3> p{};
    if (mapped)
      (void)read_pod(mem, a + kActorPos, p);
    const f32 alpha = mapped ? actor_model_alpha(mem, a) : -1.0f;
    platform::log_printf("memfiles: held +%df target=%#lx lifter_st=%u->%u astate=%u->%u verb=%#x->%#x alpha=%.2f pos=%.1f,%.1f,%.1f",
                         f, static_cast<unsigned long>(a), g_jobs.held_watch_lstate, lst,
                         g_jobs.held_watch_astate, ast, g_jobs.held_watch_verb, verb,
                         static_cast<double>(alpha), static_cast<double>(p[0]), static_cast<double>(p[1]),
                         static_cast<double>(p[2]));
    g_jobs.held_watch_lstate = lst;
    g_jobs.held_watch_astate = ast;
    g_jobs.held_watch_verb = verb;
  }
  if (!mapped || ast >= game::kActorStateDead || g_jobs.held_watch_frames <= 0)
    g_jobs.held_watch_actor = 0;
}

void record_spawned_held_actor(uptr actor) noexcept {
  for (usize i = 0; i < g_jobs.spawned_count; ++i) {
    if (g_jobs.spawned[i] == actor)
      return;
  }
  if (g_jobs.spawned_count < kHeldSpawnedMax)
    g_jobs.spawned[g_jobs.spawned_count++] = actor;
  else
    g_jobs.spawned[kHeldSpawnedMax - 1] = actor;
}

void apply_held_actor_state(const game::GameEnv& env, uptr target, const MemfileHeld& h) noexcept {
  auto& mem = *env.mem;
  actor_apply_transform(env, target, h.pos, h.rot);
  if ((h.flags & kHeldFLife) != 0)
    (void)set_actor_life(env, target, h.life);
  if (h.actor_bb)
    (void)restore_bb_blob(actor_own_blackboard(mem, target), h.actor_bb.span());
  if (h.ai_bb)
    (void)restore_bb_blob(actor_ai_blackboard(mem, target), h.ai_bb.span());
  if ((h.flags & kHeldFCucco) != 0) {
    if ((h.cucco.flags & kCuccoFHome) != 0)
      (void)write_home_pos(mem, target, h.cucco.home_pos);
    if ((h.cucco.flags & kCuccoFWater) != 0)
      restore_water_contact(mem, target, h.cucco);
    if ((h.cucco.flags & kCuccoFDrown) == 0 && cucco_fade_active(h.cucco))
      restore_model_fade(mem, target, h.cucco);
  }
}

// Puts `target` in Link's hands: ActorLink set, lifter forced to lift it, the lift animation, the
// player's lift flag and the Lift action verb on Link's BSA.
bool bind_held_actor(const game::GameEnv& env, uptr link, uptr target) noexcept {
  auto& mem = *env.mem;
  const uptr lifter = link_lifter_comp(mem, link);
  if (!lifter)
    return false;
  alignas(8) std::array<u64, 3> link_obj = {env.main_base + env.build->event_req_sub_vt + 0x10u, 0u,
                                            0x1FFFFFFFFull};
  game::call_game<void(void*, uptr, u16)>(env.main_base, env.build->actor_link_set, link_obj.data(),
                                          target, u16{0});
  static constexpr char kEmptyKey[] = "";
  const char* key = kEmptyKey;
  const bool ok = game::call_game<bool(uptr, void*, const char* const*, bool)>(
      env.main_base, env.build->lifter_force_lift, lifter, link_obj.data(), &key, true);
  int bsa_rc = -1;
  if (ok) {
    game::call_game<void(uptr, void*)>(env.main_base, env.build->player_lift_anim, link,
                                       link_obj.data());
    const uptr player = comp_at(mem, link, kCompPlayer, 0x1914u, MemPerm::ReadWrite);
    if (player && mem.read_ptr(player + 0x18u).value_or(0) == link) {
      const u32 f = mem.read<u32>(player + kPlayerLiftFlags).value_or(0);
      (void)mem.write<u32>(player + kPlayerLiftFlags, f | 2u);
    }
    if (const uptr link_bsa = actor_bsa_comp(mem, link))
      bsa_rc = bsa_request_verb(env, link_bsa, kActionVerbLift, 1u, 0x101u);
  }
  platform::log_printf("memfiles: bind_held_actor target=%#lx force_lift=%d state=%u bsa_lift_rc=%d",
                       static_cast<unsigned long>(target), ok ? 1 : 0,
                       static_cast<unsigned>(mem.read<u32>(lifter + kLifterState).value_or(0)), bsa_rc);
  game::call_game<void(void*)>(env.main_base, env.build->event_req_sub_dtor, link_obj.data());
  return ok;
}

uptr find_held_actor(platform::IMemory& mem, const MemfileHeld& h, uptr link) noexcept {
  uptr found = 0;
  game::walk_actors([&](uptr actor) noexcept {
    if (actor == link)
      return true;
    const auto id = game::actor_instance_id(actor);
    if (!id || *id != h.instance_id)
      return true;
    FixedString<64> name{};
    if (!actor_name(mem, actor, name) || (h.name_hash && fnv1a_str(name.view()) != h.name_hash))
      return true;
    if (actor_state(mem, actor) >= game::kActorStateDead)
      return true;
    found = actor;
    return false;
  });
  return found;
}

}  // namespace

// --- Blackboard primitive snapshot ----------------------------------------------------------------

bool capture_bb_blob(uptr bb, std::span<u8> dst, u32& len_out) noexcept {
  len_out = 0;
  const auto env = game::active_env();
  if (!env.valid() || !bb)
    return false;
  auto& mem = *env.mem;

  std::array<u16, kBbTablesN> counts{};
  std::array<uptr, kBbTablesN> ptrs{};
  u32 total = static_cast<u32>(kBbTablesN * sizeof(u16));
  bool any = false;
  for (usize t = 0; t < kBbTablesN; ++t) {
    const u32 cnt = mem.read<u32>(bb + kBbTables[t].count_off).value_or(0);
    if (cnt == 0 || cnt > kBbTableMax)
      continue;
    const uptr p = mem.read_ptr(bb + kBbTables[t].ptr_off).value_or(0);
    const usize bytes = static_cast<usize>(cnt) * kBbTables[t].elem_size;
    if (!p || !mem.is_mapped(p, bytes, MemPerm::Read))
      continue;
    counts[t] = static_cast<u16>(cnt);
    ptrs[t] = p;
    total += static_cast<u32>(bytes);
    any = true;
  }
  if (!any || total > dst.size())
    return false;

  u32 at = 0;
  std::memcpy(dst.data(), counts.data(), sizeof(counts));
  at += static_cast<u32>(sizeof(counts));
  for (usize t = 0; t < kBbTablesN; ++t) {
    if (counts[t] == 0)
      continue;
    const u32 bytes = static_cast<u32>(counts[t]) * kBbTables[t].elem_size;
    if (!mem.read_bytes(ptrs[t], {dst.data() + at, bytes}))
      return false;
    at += bytes;
  }
  len_out = total;
  return true;
}

bool restore_bb_blob(uptr bb, std::span<const u8> src) noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !bb || src.size() < kBbTablesN * sizeof(u16))
    return false;
  auto& mem = *env.mem;

  std::array<u16, kBbTablesN> counts{};
  std::memcpy(counts.data(), src.data(), sizeof(counts));
  u32 at = static_cast<u32>(sizeof(counts));
  bool wrote = false;
  for (usize t = 0; t < kBbTablesN; ++t) {
    const u32 bytes = static_cast<u32>(counts[t]) * kBbTables[t].elem_size;
    if (counts[t] == 0)
      continue;
    if (at + bytes > src.size())
      break;
    if (mem.read<u32>(bb + kBbTables[t].count_off).value_or(0) == counts[t]) {
      const uptr dst = mem.read_ptr(bb + kBbTables[t].ptr_off).value_or(0);
      if (dst && mem.is_mapped(dst, bytes, MemPerm::ReadWrite)) {
        if (kBbTables[t].is_float) {
          for (u32 k = 0; k < bytes / 4u; ++k) {
            f32 v = 0.0f;
            std::memcpy(&v, src.data() + at + k * 4u, 4);
            if (v == v && v > -1e9f && v < 1e9f) {
              (void)mem.write<f32>(dst + k * 4u, v);
              wrote = true;
            }
          }
        } else if (mem.write_bytes(dst, {src.data() + at, bytes})) {
          wrote = true;
        }
      }
    }
    at += bytes;
  }
  return wrote;
}

// --- scene actors ---------------------------------------------------------------------------------

bool capture_actors_and_cuccos(MemfileSlot& slot, MemfilePool& pool) noexcept {
  slot.actors.reset();
  slot.actor_count = 0;
  slot.actor_bb.reset();
  slot.cuccos.reset();
  slot.cucco_count = 0;
  slot.have_actors = false;
  slot.actors_truncated = false;

  const auto env = game::active_env();
  if (!env.valid())
    return true;
  auto& mem = *env.mem;

  const uptr link = game::link_actor();
  const uptr cam_actor = camera_actor(env);
  auto scratch = game_scratch();
  const auto bb_pool = scratch.array<u8>(kMemfileBbPoolMax);
  const auto actors = scratch.array<MemfileActor>(kMemfileActorsMax);
  const auto cuccos = scratch.array<MemfileCucco>(kMemfileCuccosMax);
  std::array<u8, kMemfileActorsMax> prio{};
  u32 count = 0, cucco_count = 0, bb_at = 0;
  bool truncated = false;

  game::walk_actors([&](uptr actor) noexcept {
    if (actor == link || actor == cam_actor)
      return;
    const auto id = game::actor_instance_id(actor);
    if (!id)
      return;
    FixedString<64> name{};
    if (!actor_name(mem, actor, name))
      return;
    const u32 state = actor_state(mem, actor);
    uptr cur_hp = 0, max_hp = 0;
    const bool has_life = actor_life_ptrs(env, actor, cur_hp, max_hp, false);
    const int p = actor_track_priority(name.view(), has_life, state);
    if (p == 0)
      return;

    u32 dst = count;
    if (dst >= kMemfileActorsMax) {
      truncated = true;
      if (p < 2)
        return;
      dst = kMemfileActorsMax;
      for (u32 i = 0; i < kMemfileActorsMax; ++i) {
        if (prio[i] < 2) {
          dst = i;
          break;
        }
      }
      if (dst >= kMemfileActorsMax)
        return;
    } else {
      ++count;
    }

    MemfileActor e{};
    e.instance_id = *id;
    e.name_hash = fnv1a_str(name.view());
    (void)read_pod(mem, actor + kActorPos, e.pos);
    (void)read_pod(mem, actor + kActorRot, e.rot);
    e.state = static_cast<u8>(state > 255u ? 255u : state);
    e.flags = static_cast<u8>((has_life ? kActorFLife : 0u) |
                              (state >= game::kActorStateDead ? kActorFDead : 0u) |
                              (name.view().starts_with("Enemy_") ? kActorFEnemy : 0u));
    if (has_life) {
      e.life = mem.read<i32>(cur_hp).value_or(0);
      e.max_life = mem.read<i32>(max_hp).value_or(0);
    }
    if (state < game::kActorStateDead && bb_at < kMemfileBbPoolMax) {
      u32 got = 0;
      if (capture_bb_blob(actor_blackboard(mem, actor), bb_pool.subspan(bb_at), got) && got > 0) {
        e.bb_off = bb_at;
        e.bb_len = got;
        bb_at += got;
        e.flags |= kActorFBb;
      }
    }
    actors[dst] = e;
    prio[dst] = static_cast<u8>(p);

    if (state < game::kActorStateDead && is_cucco_name(name.view()) && cucco_count < kMemfileCuccosMax) {
      MemfileCucco c{};
      if (capture_cucco_state(env, actor, *id, e.name_hash, c))
        cuccos[cucco_count++] = c;
    }
  });

  // An instance id shared by two live actors can't be matched back on load: drop it.
  std::array<u8, kMemfileActorsMax> seen{};
  game::walk_actors([&](uptr actor) noexcept {
    const auto id = game::actor_instance_id(actor);
    if (!id)
      return;
    for (u32 i = 0; i < count; ++i) {
      if (actors[i].instance_id == *id && seen[i] < 2)
        ++seen[i];
    }
  });
  u32 dups = 0;
  for (u32 i = 0; i < count;) {
    if (seen[i] > 1) {
      const u64 id = actors[i].instance_id;
      actors[i] = actors[--count];
      seen[i] = seen[count];
      for (u32 k = 0; k < cucco_count;) {
        if (cuccos[k].instance_id == id)
          cuccos[k] = cuccos[--cucco_count];
        else
          ++k;
      }
      ++dups;
    } else {
      ++i;
    }
  }
  if (dups)
    platform::log_printf("memfiles: skipped %u colliding actor ID(s) during capture", dups);

  if (count > 0) {
    slot.actors = MemfileBuf::alloc_array<MemfileActor>(pool, count);
    if (!slot.actors)
      return false;
    std::memcpy(slot.actors.data(), actors.data(), count * sizeof(MemfileActor));
    slot.actor_count = count;
  }
  if (bb_at > 0) {
    slot.actor_bb = MemfileBuf::alloc(pool, bb_at);
    if (!slot.actor_bb)
      return false;
    std::memcpy(slot.actor_bb.data(), bb_pool.data(), bb_at);
  }
  if (cucco_count > 0) {
    slot.cuccos = MemfileBuf::alloc_array<MemfileCucco>(pool, cucco_count);
    if (!slot.cuccos)
      return false;
    std::memcpy(slot.cuccos.data(), cuccos.data(), cucco_count * sizeof(MemfileCucco));
    slot.cucco_count = cucco_count;
  }
  slot.have_actors = true;
  slot.actors_truncated = truncated;
  return true;
}

void restore_actors_pass(const MemfileSlot& st, bool first, bool last) noexcept {
  if (!st.have_actors)
    return;
  const auto env = game::active_env();
  if (!env.valid())
    return;
  auto& mem = *env.mem;
  if (first)
    g_jobs.bb_done.fill(0);

  const uptr link = game::link_actor();
  const uptr cam_actor = camera_actor(env);
  const auto* saved = st.actors ? st.actors.as<MemfileActor>() : nullptr;
  const auto* saved_cuccos = st.cuccos ? st.cuccos.as<MemfileCucco>() : nullptr;
  std::array<u8, kMemfileActorsMax> used{};
  u32 moved = 0, hp = 0, bb = 0, dead = 0, missing = 0;

  game::walk_actors([&](uptr actor) noexcept {
    if (actor == link || actor == cam_actor)
      return;
    const auto id = game::actor_instance_id(actor);
    if (!id)
      return;
    FixedString<64> name{};
    if (!actor_name(mem, actor, name))
      return;
    const u32 state = actor_state(mem, actor);
    const u32 nh = fnv1a_str(name.view());

    i32 match_idx = -1;
    for (u32 i = 0; saved && i < st.actor_count; ++i) {
      if (saved[i].instance_id == *id && (saved[i].name_hash == 0 || saved[i].name_hash == nh)) {
        match_idx = static_cast<i32>(i);
        break;
      }
    }

    if (match_idx >= 0) {
      const auto mi = static_cast<usize>(match_idx);
      if (used[mi])
        return;
      uptr cur_hp = 0, max_hp = 0;
      if (!actor_track_priority(name.view(), actor_life_ptrs(env, actor, cur_hp, max_hp, false), state))
        return;
      used[mi] = 1;
      const MemfileActor& m = saved[mi];
      if ((m.flags & kActorFDead) != 0) {
        if (state < game::kActorStateDead) {
          request_delete(env, actor);
          ++dead;
        }
        return;
      }
      if (state >= game::kActorStateDead)
        return;
      std::array<f32, 3> cp{};
      std::array<f32, 9> cr{};
      bool differs = !read_pod(mem, actor + kActorPos, cp) || !read_pod(mem, actor + kActorRot, cr);
      for (usize i = 0; !differs && i < 3; ++i)
        differs = cp[i] - m.pos[i] > 0.01f || cp[i] - m.pos[i] < -0.01f;
      for (usize i = 0; !differs && i < 9; ++i)
        differs = cr[i] - m.rot[i] > 0.001f || cr[i] - m.rot[i] < -0.001f;
      if (differs) {
        actor_apply_transform(env, actor, m.pos, m.rot);
        ++moved;
      }
      if ((m.flags & kActorFLife) != 0 && set_actor_life(env, actor, m.life))
        ++hp;
      if (!g_jobs.bb_done[mi] && restore_bb_entry(st, m, actor_blackboard(mem, actor))) {
        g_jobs.bb_done[mi] = 1;
        ++bb;
      }
      if (is_cucco_name(name.view())) {
        const bool is_held = st.held.valid && st.held.instance_id && st.held.instance_id == *id;
        for (u32 ci = 0; saved_cuccos && ci < st.cucco_count; ++ci) {
          const MemfileCucco& c = saved_cuccos[ci];
          if (c.instance_id != *id || (c.name_hash != 0 && c.name_hash != nh))
            continue;
          if ((c.flags & kCuccoFHome) != 0)
            (void)write_home_pos(mem, actor, c.home_pos);
          // The held Cucco's drowning waits for the bind: lifting it interrupts InterruptDrown.
          if (!is_held) {
            if ((c.flags & kCuccoFDrown) != 0)
              queue_drown_job(env, actor, c);
            else if (cucco_fade_active(c))
              restore_model_fade(mem, actor, c);
          }
          break;
        }
        if (st.have_pos)
          watch_nearby_cucco(mem, actor,
                             {static_cast<f32>(st.x), static_cast<f32>(st.y), static_cast<f32>(st.z)});
      }
      return;
    }

    // Not saved: a nearby running Banc enemy missing from an untruncated snapshot was dead.
    if (st.actors_truncated || !st.have_pos)
      return;
    if (state < 4u || state > 6u || !name.view().starts_with("Enemy_"))
      return;
    std::array<f32, 3> p{};
    if (!read_pod(mem, actor + kActorPos, p))
      return;
    const f32 dx = p[0] - static_cast<f32>(st.x);
    const f32 dy = p[1] - static_cast<f32>(st.y);
    const f32 dz = p[2] - static_cast<f32>(st.z);
    if (dx * dx + dy * dy + dz * dz <= kActorDeadRadius * kActorDeadRadius) {
      request_delete(env, actor);
      ++missing;
    }
  });
  if (moved || hp || bb || dead || missing || last)
    platform::log_printf("memfiles: actors pass%s%s: %u moved, %u hp, %u bb, %u dead, %u missing enemies removed",
                         first ? " first" : "", last ? " last" : "", moved, hp, bb, dead, missing);
}

// --- held actor -----------------------------------------------------------------------------------

bool capture_held_actor(MemfileSlot& slot, MemfilePool& pool) noexcept {
  slot.held.clear();
  const auto env = game::active_env();
  if (!env.valid())
    return true;
  auto& mem = *env.mem;

  const uptr link = game::link_actor();
  const uptr target = lifter_held_actor(mem, link_lifter_comp(mem, link));
  if (!target || target == link)
    return true;
  FixedString<64> name{};
  if (!actor_name(mem, target, name))
    return true;
  FixedString<64> pack{};
  if (!game::actor_pack_name(target, pack) || pack.empty())
    pack = name;

  auto& h = slot.held;
  h.valid = true;
  h.instance_id = game::actor_instance_id(target).value_or(0);
  h.name_hash = fnv1a_str(name.view());
  const usize pn = pack.size() < (kHeldNameLen - 1) ? pack.size() : (kHeldNameLen - 1);
  std::memcpy(h.pack_name.data(), pack.c_str(), pn);
  h.pack_name[pn] = '\0';
  (void)read_pod(mem, target + kActorPos, h.pos);
  (void)read_pod(mem, target + kActorRot, h.rot);

  uptr cur_hp = 0, max_hp = 0;
  if (actor_life_ptrs(env, target, cur_hp, max_hp, false)) {
    h.flags |= kHeldFLife;
    h.life = mem.read<i32>(cur_hp).value_or(0);
    h.max_life = mem.read<i32>(max_hp).value_or(0);
  }

  const auto keep_bb = [&](uptr bb, MemfileBuf& dst) noexcept {
    auto scratch = game_scratch();
    const auto buf = scratch.array<u8>(kHeldBbMax);
    u32 len = 0;
    if (!capture_bb_blob(bb, buf, len) || len == 0)
      return true;
    dst = MemfileBuf::alloc(pool, len);
    if (dst)
      std::memcpy(dst.data(), buf.data(), len);
    return static_cast<bool>(dst);
  };
  if (!keep_bb(actor_own_blackboard(mem, target), h.actor_bb) ||
      !keep_bb(actor_ai_blackboard(mem, target), h.ai_bb))
    return false;

  if (is_cucco_name(name.view()) || is_cucco_name(pack.view())) {
    if (capture_cucco_state(env, target, h.instance_id, h.name_hash, h.cucco))
      h.flags |= kHeldFCucco;
  }
  return true;
}

void drop_link_held_actor() noexcept {
  const auto env = game::active_env();
  if (!env.valid())
    return;
  const uptr lifter = link_lifter_comp(*env.mem, game::link_actor());
  if (lifter && (env.mem->read<u32>(lifter + kLifterState).value_or(0) & ~1u) == 2u)
    (void)game::call_game<bool(uptr, int, f32, f32)>(env.main_base, env.build->lifter_drop, lifter,
                                                     0, 1.0f, 0.0f);
}

void delete_spawned_held_actors() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || g_jobs.spawned_count == 0)
    return;
  auto& mem = *env.mem;
  const uptr link = game::link_actor();
  u32 deleted = 0;
  game::walk_actors([&](uptr actor) noexcept {
    // Never a Banc actor, even if an address was reused.
    if (actor == link || game::actor_instance_id(actor) ||
        actor_state(mem, actor) >= game::kActorStateDead)
      return;
    for (usize i = 0; i < g_jobs.spawned_count; ++i) {
      if (g_jobs.spawned[i] == actor) {
        request_delete(env, actor);
        g_jobs.spawned[i] = 0;
        ++deleted;
        break;
      }
    }
  });
  g_jobs.spawned_count = 0;
  if (deleted)
    platform::log_printf("memfiles: cleaned up %u previously spawned held actor(s)", deleted);
}

void cancel_held_restore() noexcept {
  if (g_held.spawn_handle)
    game::actor_spawn_cancel(g_held.spawn_handle);
  g_held = HeldRestore{};
}

void begin_held_restore() noexcept {
  cancel_held_restore();
  g_held.active = true;
}

bool step_held_restore(const MemfileSlot& st, usize slot_idx) noexcept {
  const MemfileHeld& h = st.held;
  const auto env = game::active_env();
  const uptr link = game::link_actor();
  if (!g_held.active || !h.valid || !env.valid() || !link) {
    cancel_held_restore();
    return false;
  }
  auto& mem = *env.mem;
  ++g_held.frames;
  const auto give_up = [&](const char* why) noexcept {
    platform::log_printf("memfile %u load: held actor %s %s", static_cast<unsigned>(slot_idx + 1),
                         h.pack_name.data(), why);
    cancel_held_restore();
    return false;
  };

  if (!g_held.target) {
    if (g_held.spawn_handle) {
      uptr spawned = 0;
      const auto res = game::actor_spawn_poll(g_held.spawn_handle, spawned);
      if (res == game::SpawnPollResult::Made && spawned) {
        g_held.target = spawned;
        record_spawned_held_actor(spawned);
      } else if (res == game::SpawnPollResult::Failed || g_held.frames > kHeldSpawnTimeout) {
        return give_up("failed to spawn");
      } else {
        return true;
      }
    } else {
      if (h.instance_id)
        g_held.target = find_held_actor(mem, h, link);
      if (!g_held.target) {
        if (h.instance_id && g_held.frames < kHeldFindFrames)
          return true;
        if (!g_held.spawn_tried && h.pack_name[0]) {
          g_held.spawn_tried = true;
          delete_spawned_held_actors();
          const Vec3 spos = st.have_pos ? Vec3{static_cast<f32>(st.x), static_cast<f32>(st.y),
                                               static_cast<f32>(st.z)}
                                        : Vec3{h.pos[0], h.pos[1], h.pos[2]};
          const f32 yaw = atan2f(h.rot[2], h.rot[0]) * kRadToDeg;
          if (game::actor_spawn_handle(std::string_view(h.pack_name.data()), spos, yaw,
                                       g_held.spawn_handle))
            return true;
        }
        return give_up("not found");
      }
    }
  }

  const uptr target = g_held.target;
  if (!actor_mapped(mem, target))
    return give_up("unmapped before bind");
  const u32 tstate = actor_state(mem, target);
  if (tstate >= game::kActorStateDead)
    return give_up("deleted before bind");
  if ((tstate & ~1u) != 4u || !actor_liftable_comp(mem, target)) {
    // Keep it at Link while it finishes appearing or waking up.
    actor_apply_transform(env, target, h.pos, h.rot);
    if (g_held.frames > kHeldSpawnTimeout)
      return give_up("never became liftable");
    return true;
  }

  const uptr lifter = link_lifter_comp(mem, link);
  if (lifter && mem.read<u32>(lifter + kLifterState).value_or(0) != 0u) {
    drop_link_held_actor();
    if (g_held.frames <= kHeldSpawnTimeout)
      return true;
  }

  if (g_held.settle > 0) {
    --g_held.settle;
    actor_apply_transform(env, target, h.pos, h.rot);
    if (g_held.settle > 0)
      return true;
  } else {
    std::array<f32, 3> cur{};
    if (read_pod(mem, target + kActorPos, cur)) {
      const f32 dx = cur[0] - h.pos[0], dy = cur[1] - h.pos[1], dz = cur[2] - h.pos[2];
      if (dx * dx + dy * dy + dz * dz > 4.0f) {
        // A distant target: move it first and let distance LOD and physics wake it.
        apply_held_actor_state(env, target, h);
        g_held.settle = kHeldSettleFrames;
        return true;
      }
    }
  }

  apply_held_actor_state(env, target, h);
  const bool bound = bind_held_actor(env, link, target);
  platform::log_printf("memfile %u load: held actor %s %#lx %s (astate=%u verb=%#x)",
                       static_cast<unsigned>(slot_idx + 1), h.pack_name.data(),
                       static_cast<unsigned long>(target), bound ? "bound" : "bind failed", tstate,
                       actor_cur_verb(mem, target));
  if (bound && h.actor_bb) {
    g_jobs.held_reapply_actor = target;
    g_jobs.held_reapply_frames = kHeldReapplyBb;
    g_jobs.held_reapply_slot = slot_idx;
  }
  if (bound) {
    const uptr lifter = link_lifter_comp(mem, link);
    g_jobs.held_watch_actor = target;
    g_jobs.held_watch_frames = kHeldWatchFrames;
    g_jobs.held_watch_lstate = lifter ? mem.read<u32>(lifter + kLifterState).value_or(3u) : 3u;
    g_jobs.held_watch_astate = tstate;
    g_jobs.held_watch_verb = actor_cur_verb(mem, target);
  }
  if ((h.flags & kHeldFCucco) != 0 && (h.cucco.flags & kCuccoFDrown) != 0)
    queue_drown_job(env, target, h.cucco);
  g_held.target = 0;
  cancel_held_restore();
  return false;
}

// --- per-frame jobs after a load -------------------------------------------------------------------

void clear_post_load_jobs() noexcept {
  clear_drown_jobs();
  g_jobs.held_reapply_actor = 0;
  g_jobs.held_reapply_frames = 0;
  g_jobs.held_watch_actor = 0;
  g_jobs.held_watch_frames = 0;
  cancel_held_restore();
}

void step_post_load_jobs(std::span<const MemfileSlot> slots) noexcept {
  const auto env = game::active_env();
  auto gd = game::active_gamedata();
  if (!env.valid() || !gd.has_value())
    return;
  const bool loading = gd->get_bool(game::field::kIsLoadingBanc.hash).value_or(false);
  if (loading || !game::link_actor()) {
    clear_drown_jobs();
    g_jobs.held_reapply_actor = 0;
    g_jobs.held_reapply_frames = 0;
    g_jobs.held_watch_actor = 0;
    g_jobs.held_watch_frames = 0;
    g_jobs.spawned_count = 0;
    return;
  }
  if (gd->game_paused())
    return;
  auto& mem = *env.mem;
  if (g_jobs.held_reapply_frames > 0 && g_jobs.held_reapply_actor) {
    --g_jobs.held_reapply_frames;
    const uptr a = g_jobs.held_reapply_actor;
    if (g_jobs.held_reapply_slot < slots.size() && actor_mapped(mem, a) &&
        actor_state(mem, a) < game::kActorStateDead) {
      const MemfileHeld& h = slots[g_jobs.held_reapply_slot].held;
      if (h.valid && h.actor_bb)
        (void)restore_bb_blob(actor_own_blackboard(mem, a), h.actor_bb.span());
    } else {
      g_jobs.held_reapply_frames = 0;
    }
    if (g_jobs.held_reapply_frames <= 0)
      g_jobs.held_reapply_actor = 0;
  }
  step_drown_jobs(env);
  step_held_watch(mem, game::link_actor());
  step_cucco_watches(mem);
}

}  // namespace gz::features
