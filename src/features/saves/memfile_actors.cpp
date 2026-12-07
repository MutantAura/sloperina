#include "features/saves/memfile.hpp"

#include <array>
#include <cstring>
#include <string_view>

#include "app/job_queue.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

// Blackboard primitive array layout inside [AIControllerBase + 0x1F8] & Actor BB [[comps+0]+0x10].
struct BbTableDesc {
  u16 count_off;
  u16 ptr_off;
  u16 elem_size;
  bool is_float;
};

constexpr usize kBbTablesN = 5;
constexpr u32 kBbTableMax = 256u;
constexpr usize kBbStructLen = 0x5A0u;

constexpr std::array<BbTableDesc, kBbTablesN> kBbTables = {{
    {0x0A8u, 0x0B0u, 4u, false},   // S32
    {0x120u, 0x128u, 4u, true},    // F32
    {0x198u, 0x1A0u, 1u, false},   // Bool
    {0x210u, 0x218u, 12u, true},   // Vec3f
    {0x558u, 0x560u, 4u, false},   // U32
}};

// Actor & component offsets (same on 1.0.0 and 1.1.1).
constexpr u32 kActorName = 0x228u;
constexpr u32 kActorComps = 0x270u;
constexpr u32 kActorHomePos = 0x2ECu;
constexpr u32 kActorPos = 0x31Cu;
constexpr u32 kActorRot = 0x328u;
constexpr u32 kActorState = 0x3A0u;
constexpr u32 kActorPreActor = 0x3D8u;
constexpr u32 kActorHomeFlags = 0x519u;
constexpr u32 kPreActorInstanceId = 0x88u;

constexpr u32 kCompVis = 0x10u;
constexpr u32 kCompAi = 0x48u;
constexpr u32 kCompPhysics = 0x50u;
constexpr u32 kCompBsa = 0x188u;
constexpr u32 kCompModel = 0x260u;
constexpr u32 kCompLife = 0x2B8u;
constexpr u32 kCompLiftable = 0x2C0u;
constexpr u32 kCompLifter = 0x2C8u;

constexpr u32 kLifeCur = 0x1C10u;
constexpr u32 kLifeMax = 0x1C18u;
constexpr u32 kParamVal = 0x08u;

constexpr u32 kLifterTargetLink = 0x1B0u;
constexpr u32 kLifterState = 0x2B0u;

constexpr u32 kBsaCurVerb = 0x54u;
constexpr u32 kBsaActionSlots = 0x1C0u;
constexpr u32 kBsaSlotFlags = 0x7Cu;
constexpr u32 kActionVerbDrown = 0x9Du;

constexpr u32 kModelAlpha = 0x80u;
constexpr u32 kModelAlphaPrev = 0x84u;
constexpr u32 kModelFadeStep = 0x11Cu;
constexpr u32 kModelDirtyFlags = 0x120u;
constexpr u32 kModelFadeFlags = 0x128u;
constexpr u32 kModelFadeActive = 0x134u;
constexpr u32 kVisFadeFlags = 0xB0u;

constexpr u32 kAmgrTreeRoot = 0x38u;
constexpr u32 kAnodeLeft = 0x00u;
constexpr u32 kAnodeRight = 0x08u;
constexpr u32 kAentryActor = 0x20u;

constexpr u32 kHeldFindFrames = 45u;
constexpr u32 kHeldSettleFrames = 2u;
constexpr u32 kHeldSpawnTimeout = 120u;
constexpr u32 kHeldReapplyBb = 4u;

constexpr f32 kActorDeadRadiusSq = 30.0f * 30.0f;

// Deferred held-actor restore state (lives in .bss, reset via cancel_held_restore()).
struct HeldRestoreState {
  enum class Phase : u8 { Idle, Finding, Spawning, Settling, Binding, ReapplyBb };
  Phase phase = Phase::Idle;
  u32 frames = 0;
  uptr target = 0;
  uptr spawn_handle = 0;
};

constinit HeldRestoreState g_held_state{};

// Scratch buffers in .bss to avoid large stack frames during capture.
constinit std::array<u8, kHeldBbMax> g_held_bb_scratch{};
constinit std::array<u8, kMemfileBbPoolMax> g_actor_bb_scratch{};
constinit std::array<MemfileActor, kMemfileActorsMax> g_actor_scratch{};
constinit std::array<MemfileCucco, kMemfileCuccosMax> g_cucco_scratch{};

bool finite_f32(f32 v) noexcept {
  return v == v && v > -100000.0f && v < 100000.0f;
}

bool finite_vec3(const std::array<f32, 3>& v) noexcept {
  return finite_f32(v[0]) && finite_f32(v[1]) && finite_f32(v[2]);
}

bool finite_mat33(const std::array<f32, 9>& m) noexcept {
  for (f32 v : m) {
    if (!(v > -10.0f && v < 10.0f))
      return false;
  }
  return true;
}

u32 fnv1a_str(std::string_view s) noexcept {
  u32 h = 2166136261u;
  const usize n = s.size() < 64u ? s.size() : 64u;
  for (usize i = 0; i < n; ++i)
    h = (h ^ static_cast<u8>(s[i])) * 16777619u;
  return h;
}

bool starts_with(std::string_view s, std::string_view prefix) noexcept {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

bool is_cucco_name(std::string_view s) noexcept {
  return starts_with(s, "Animal_Kokko") || starts_with(s, "Npc_Kokko");
}

bool is_enemy_name(std::string_view s) noexcept {
  return starts_with(s, "Enemy_");
}

bool read_cstr(platform::IMemory& mem, uptr addr, FixedString<64>& out) noexcept {
  out.clear();
  if (!addr || !mem.is_mapped(addr, 16, platform::MemPerm::Read))
    return false;
  char buf[64]{};
  if (!mem.read_bytes(addr, {reinterpret_cast<u8*>(buf), sizeof(buf) - 1}))
    return false;
  buf[sizeof(buf) - 1] = '\0';
  out.assign(buf);
  return !out.empty();
}

uptr actor_component(platform::IMemory& mem, uptr actor, u32 comp_off, usize min_len,
                     platform::MemPerm perm) noexcept {
  auto comps = mem.read_ptr(actor + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return 0;
  auto comp = mem.read_ptr(*comps + comp_off);
  if (!comp || (*comp & 7u) != 0 || !mem.is_mapped(*comp, min_len, perm))
    return 0;
  return *comp;
}

uptr actor_ai_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  const uptr ai = actor_component(mem, actor, kCompAi, 0x30u, platform::MemPerm::Read);
  if (!ai)
    return 0;
  auto ctrl_set = mem.read_ptr(ai + 0x28u);
  if (!ctrl_set || (*ctrl_set & 7u) != 0)
    return 0;
  auto set_cnt = mem.read<u32>(*ctrl_set);
  if (!set_cnt || *set_cnt == 0 || *set_cnt > 32u)
    return 0;
  auto set_arr = mem.read_ptr(*ctrl_set + 0x08u);
  if (!set_arr || (*set_arr & 7u) != 0 ||
      !mem.is_mapped(*set_arr, static_cast<usize>(*set_cnt) * 8u, platform::MemPerm::Read)) {
    return 0;
  }
  for (u32 i = 0; i < *set_cnt; ++i) {
    auto entry = mem.read_ptr(*set_arr + static_cast<usize>(i) * 8u);
    if (!entry || (*entry & 7u) != 0)
      continue;
    auto ctrl = mem.read_ptr(*entry + 0x18u);
    if (!ctrl || (*ctrl & 7u) != 0 || !mem.is_mapped(*ctrl, 0x200u, platform::MemPerm::Read))
      continue;
    auto owner = mem.read_ptr(*ctrl + 0x1F0u);
    if (!owner || *owner != actor)
      continue;
    auto bb = mem.read_ptr(*ctrl + 0x1F8u);
    if (bb && (*bb & 7u) == 0 && mem.is_mapped(*bb, kBbStructLen, platform::MemPerm::ReadWrite))
      return *bb;
  }
  return 0;
}

uptr actor_own_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  const uptr bb_comp = actor_component(mem, actor, 0x00u, 0x18u, platform::MemPerm::Read);
  if (!bb_comp)
    return 0;
  auto bb = mem.read_ptr(bb_comp + 0x10u);
  if (!bb || (*bb & 7u) != 0 || !mem.is_mapped(*bb, kBbStructLen, platform::MemPerm::ReadWrite))
    return 0;
  return *bb;
}

uptr actor_blackboard(platform::IMemory& mem, uptr actor) noexcept {
  if (uptr bb = actor_ai_blackboard(mem, actor))
    return bb;
  return actor_own_blackboard(mem, actor);
}

bool actor_life_addrs(const game::GameEnv& env, uptr actor, uptr& cur_out, uptr& max_out,
                      bool for_write) noexcept {
  auto& mem = *env.mem;
  const uptr life_comp = actor_component(mem, actor, kCompLife, 0x1C20u, platform::MemPerm::Read);
  if (!life_comp)
    return false;
  auto vt = mem.read_ptr(life_comp);
  if (!vt || *vt != env.main_base + env.build->vt_life)
    return false;
  auto cur_param = mem.read_ptr(life_comp + kLifeCur);
  auto max_param = mem.read_ptr(life_comp + kLifeMax);
  if (!cur_param || !max_param || (*cur_param & 7u) != 0 || (*max_param & 7u) != 0)
    return false;
  const auto perm = for_write ? platform::MemPerm::ReadWrite : platform::MemPerm::Read;
  if (!mem.is_mapped(*cur_param + kParamVal, 4, perm) ||
      !mem.is_mapped(*max_param + kParamVal, 4, perm)) {
    return false;
  }
  cur_out = *cur_param + kParamVal;
  max_out = *max_param + kParamVal;
  return true;
}

uptr actor_home_pos_addr(platform::IMemory& mem, uptr actor, bool for_write) noexcept {
  const auto perm = for_write ? platform::MemPerm::ReadWrite : platform::MemPerm::Read;
  uptr at = mem.is_mapped(actor + kActorHomePos, 12, perm) ? (actor + kActorHomePos) : 0;
  auto hflags = mem.read<u8>(actor + kActorHomeFlags);
  if (hflags && (*hflags & 2u) != 0) {
    const uptr phys = actor_component(mem, actor, kCompPhysics, 0x28u, platform::MemPerm::Read);
    if (phys) {
      if (auto a = mem.read_ptr(phys + 0x20u); a && (*a & 7u) == 0) {
        if (auto b = mem.read_ptr(*a + 0x180u); b && (*b & 7u) == 0 && mem.is_mapped(*b + 0x10u, 12, perm))
          at = *b + 0x10u;
      }
    }
  }
  return at;
}

bool capture_cucco_state(platform::IMemory& mem, uptr actor, u64 instance_id, u32 name_hash,
                         MemfileCucco& out) noexcept {
  out = MemfileCucco{};
  out.instance_id = instance_id;
  out.name_hash = name_hash;
  out.active_node = 0xFFFFu;
  out.air_val = -1.0f;

  if (uptr home = actor_home_pos_addr(mem, actor, false)) {
    std::array<f32, 3> hp{};
    if (mem.read_bytes(home, {reinterpret_cast<u8*>(hp.data()), 12}) && finite_vec3(hp)) {
      out.home_pos = hp;
      out.flags |= kCuccoFHome;
    }
  }

  // ModelComponent fade/visibility state.
  if (uptr model = actor_component(mem, actor, kCompModel, 0x140u, platform::MemPerm::Read)) {
    auto active = mem.read<u8>(model + kModelFadeActive);
    auto alpha = mem.read<f32>(model + kModelAlpha);
    auto step = mem.read<f32>(model + kModelFadeStep);
    auto fflags = mem.read<u32>(model + kModelFadeFlags);
    if (active && alpha && step && fflags) {
      out.model_fade_active = *active;
      out.model_alpha = *alpha;
      out.model_fade_step = *step;
      out.model_fade_flags = *fflags;
      if (uptr vis = actor_component(mem, actor, kCompVis, 0xC0u, platform::MemPerm::Read)) {
        if (auto vf = mem.read<u8>(vis + kVisFadeFlags))
          out.model_vis_flags = *vf;
      }
      if (*active != 0 || *alpha < 0.999f)
        out.flags |= kCuccoFFade;
    }
  }

  // BSA drown verb detection.
  if (uptr bsa = actor_component(mem, actor, kCompBsa, 0x200u, platform::MemPerm::Read)) {
    if (auto verb = mem.read<u32>(bsa + kBsaCurVerb); verb && *verb == kActionVerbDrown) {
      out.flags |= kCuccoFDrown;
    }
  }

  return out.flags != 0;
}

void restore_cucco_state(const game::GameEnv& env, uptr actor, const MemfileCucco& c) noexcept {
  auto& mem = *env.mem;
  if ((c.flags & kCuccoFHome) != 0 && finite_vec3(c.home_pos)) {
    if (uptr home = actor_home_pos_addr(mem, actor, true))
      (void)mem.write_bytes(home, {reinterpret_cast<const u8*>(c.home_pos.data()), 12});
  }
  if ((c.flags & kCuccoFFade) != 0) {
    if (uptr model = actor_component(mem, actor, kCompModel, 0x140u, platform::MemPerm::ReadWrite)) {
      (void)mem.write<f32>(model + kModelAlpha, c.model_alpha);
      (void)mem.write<f32>(model + kModelAlphaPrev, c.model_alpha);
      (void)mem.write<f32>(model + kModelFadeStep, c.model_fade_step);
      (void)mem.write<u32>(model + kModelFadeFlags, c.model_fade_flags);
      (void)mem.write<u8>(model + kModelFadeActive, c.model_fade_active);
      if (auto dirty = mem.read<u32>(model + kModelDirtyFlags))
        (void)mem.write<u32>(model + kModelDirtyFlags, *dirty | 1u);
      if (uptr vis = actor_component(mem, actor, kCompVis, 0xC0u, platform::MemPerm::ReadWrite))
        (void)mem.write<u8>(vis + kVisFadeFlags, c.model_vis_flags);
    }
  }
  if ((c.flags & kCuccoFDrown) != 0 && env.build->bsa_set_action_verb) {
    // Schedule deferred InterruptDrown request via JobQueue so physics settles first.
    const app::JobKey key = app::make_job_key(0x4Du, static_cast<u32>(c.instance_id));
    (void)app::job_queue().submit(
        key,
        [](app::JobState& st) noexcept -> app::JobStatus {
          const auto env_now = game::active_env();
          if (!env_now.valid() || !env_now.build->bsa_set_action_verb)
            return app::JobStatus::Done;
          if (++st.step < 2u)
            return app::JobStatus::Continue;
          const uptr a = game::actor_find_instance(st.args[0]);
          if (!a)
            return app::JobStatus::Done;
          const uptr bsa =
              actor_component(*env_now.mem, a, kCompBsa, 0x200u, platform::MemPerm::ReadWrite);
          if (!bsa)
            return app::JobStatus::Done;
          if (auto slot0 = env_now.mem->read_ptr(bsa + kBsaActionSlots);
              slot0 && (*slot0 & 7u) == 0) {
            if (auto sf = env_now.mem->read<u8>(*slot0 + kBsaSlotFlags))
              (void)env_now.mem->write<u8>(*slot0 + kBsaSlotFlags, static_cast<u8>(*sf & ~2u));
          }
          alignas(8) std::array<u8, 0x60> req{};
          const u32 qnan = 0x7FC00000u, four = 4u, c11a = 0x11Au, c10 = 0x10u;
          const u32 slot_id = 0u, verb = kActionVerbDrown;
          const u16 flags = 0u;
          std::memcpy(req.data() + 0x00, &qnan, 4);
          std::memcpy(req.data() + 0x0C, &qnan, 4);
          std::memcpy(req.data() + 0x18, &qnan, 4);
          std::memcpy(req.data() + 0x24, &four, 4);
          std::memcpy(req.data() + 0x28, &c11a, 4);
          std::memcpy(req.data() + 0x2C, &qnan, 4);
          std::memcpy(req.data() + 0x30, &qnan, 4);
          std::memcpy(req.data() + 0x34, &c10, 4);
          std::memcpy(req.data() + 0x48, &slot_id, 4);
          std::memcpy(req.data() + 0x4C, &verb, 4);
          std::memcpy(req.data() + 0x50, &flags, 2);
          (void)game::call_game<int(uptr, const void*, bool)>(
              env_now.main_base, env_now.build->bsa_set_action_verb, bsa, req.data(), true);
          return app::JobStatus::Done;
        },
        {c.instance_id, 0, 0, 0});
  }
}

uptr handle_actor_from_link(const game::GameEnv& env, uptr link_addr) noexcept {
  auto& mem = *env.mem;
  // ActorLink: entry ptr at +0x08, gen at +0x10; entry->actor at +0x20.
  auto entry = mem.read_ptr(link_addr + 0x08u);
  if (!entry || (*entry & 7u) != 0)
    return 0;
  auto actor = mem.read_ptr(*entry + kAentryActor);
  if (!actor || (*actor & 7u) != 0 ||
      !mem.is_mapped(*actor, kActorPreActor + 8u, platform::MemPerm::Read)) {
    return 0;
  }
  return *actor;
}

template <typename Fn>
void walk_actor_tree(const game::GameEnv& env, Fn&& fn) noexcept {
  auto& mem = *env.mem;
  auto holder = mem.read_ptr(env.main_base + env.build->actor_mgr_ptr);
  if (!holder || *holder < 0x1000u)
    return;
  auto root = mem.read_ptr(*holder + kAmgrTreeRoot);
  if (!root || (*root & 7u) != 0)
    return;

  std::array<uptr, 64> stack{};
  usize sp = 0;
  stack[sp++] = *root;
  u32 visits = 0;
  while (sp > 0 && visits < 4096u) {
    const uptr node = stack[--sp];
    if (!node || (node & 7u) != 0 || !mem.is_mapped(node, 0x30u, platform::MemPerm::Read))
      continue;
    ++visits;
    if (auto right = mem.read_ptr(node + kAnodeRight); right && *right && sp < stack.size())
      stack[sp++] = *right;
    if (auto left = mem.read_ptr(node + kAnodeLeft); left && *left && sp < stack.size())
      stack[sp++] = *left;
    auto actor = mem.read_ptr(node + 0x18u);
    if (!actor || (*actor & 7u) != 0 ||
        !mem.is_mapped(*actor, kActorPreActor + 8u, platform::MemPerm::Read)) {
      continue;
    }
    fn(*actor);
  }
}

void bind_held_actor(const game::GameEnv& env, uptr link, uptr target) noexcept {
  if (!env.build->actor_link_set || !env.build->lifter_force_lift)
    return;
  const uptr lifter =
      actor_component(*env.mem, link, kCompLifter, kLifterState + 4u, platform::MemPerm::ReadWrite);
  if (!lifter)
    return;
  alignas(8) std::array<u8, 0x20> actor_link{};
  game::call_game<void(void*, uptr, u16)>(env.main_base, env.build->actor_link_set,
                                          actor_link.data(), target, u16{0});
  const char* key = "Default";
  (void)game::call_game<bool(uptr, void*, const char* const*, bool)>(
      env.main_base, env.build->lifter_force_lift, lifter, actor_link.data(), &key, true);
  if (env.build->player_lift_anim) {
    game::call_game<void(uptr, void*)>(env.main_base, env.build->player_lift_anim, link,
                                       actor_link.data());
  }
}

}  // namespace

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
    auto cnt = mem.read<u32>(bb + kBbTables[t].count_off);
    if (!cnt || *cnt == 0 || *cnt > kBbTableMax)
      continue;
    auto p = mem.read_ptr(bb + kBbTables[t].ptr_off);
    const usize bytes = static_cast<usize>(*cnt) * kBbTables[t].elem_size;
    if (!p || !mem.is_mapped(*p, bytes, platform::MemPerm::Read))
      continue;
    counts[t] = static_cast<u16>(*cnt);
    ptrs[t] = *p;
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
    auto live_cnt = mem.read<u32>(bb + kBbTables[t].count_off);
    if (live_cnt && *live_cnt == counts[t]) {
      auto dst = mem.read_ptr(bb + kBbTables[t].ptr_off);
      if (dst && mem.is_mapped(*dst, bytes, platform::MemPerm::ReadWrite)) {
        if (kBbTables[t].is_float) {
          const u32 nf = bytes / 4u;
          for (u32 k = 0; k < nf; ++k) {
            f32 v = 0.0f;
            std::memcpy(&v, src.data() + at + k * 4u, 4);
            if (v == v && v > -1e9f && v < 1e9f) {
              (void)mem.write<f32>(*dst + k * 4u, v);
              wrote = true;
            }
          }
        } else {
          if (mem.write_bytes(*dst, {src.data() + at, bytes}))
            wrote = true;
        }
      }
    }
    at += bytes;
  }
  return wrote;
}

bool capture_actors_and_cuccos(MemfileSlot& slot, MemfilePool& pool) noexcept {
  const auto env = game::active_env();
  if (!env.valid())
    return true;
  auto& mem = *env.mem;

  const uptr link = game::link_actor();
  u32 actor_count = 0;
  u32 cucco_count = 0;
  u32 bb_at = 0;
  bool truncated = false;

  walk_actor_tree(env, [&](uptr actor) {
    if (actor == link)
      return;
    auto id = game::actor_instance_id(actor);
    if (!id.has_value() || *id == 0 || *id == ~u64{0} || *id == 0xFFFFFFFFull)
      return;
    if (actor_count >= kMemfileActorsMax) {
      truncated = true;
      return;
    }

    FixedString<64> name{};
    auto name_ptr = mem.read_ptr(actor + kActorName);
    if (!name_ptr || !read_cstr(mem, *name_ptr, name))
      return;

    MemfileActor e{};
    e.instance_id = *id;
    e.name_hash = fnv1a_str(name.view());
    if (!mem.read_bytes(actor + kActorPos, {reinterpret_cast<u8*>(e.pos.data()), 12}) ||
        !mem.read_bytes(actor + kActorRot, {reinterpret_cast<u8*>(e.rot.data()), 36})) {
      return;
    }
    e.state = static_cast<u8>(mem.read<u32>(actor + kActorState).value_or(0));
    if (is_enemy_name(name.view()))
      e.flags |= kActorFEnemy;

    uptr cur_hp = 0, max_hp = 0;
    if (actor_life_addrs(env, actor, cur_hp, max_hp, false)) {
      e.life = mem.read<i32>(cur_hp).value_or(0);
      e.max_life = mem.read<i32>(max_hp).value_or(0);
      e.flags |= kActorFLife;
      if (e.life <= 0)
        e.flags |= kActorFDead;
    }

    if (uptr bb = actor_blackboard(mem, actor); bb && bb_at < kMemfileBbPoolMax) {
      u32 got = 0;
      if (capture_bb_blob(bb, {g_actor_bb_scratch.data() + bb_at, kMemfileBbPoolMax - bb_at},
                          got) &&
          got > 0) {
        e.bb_off = bb_at;
        e.bb_len = got;
        bb_at += got;
        e.flags |= kActorFBb;
      }
    }

    g_actor_scratch[actor_count++] = e;

    if (is_cucco_name(name.view()) && cucco_count < kMemfileCuccosMax) {
      MemfileCucco c{};
      if (capture_cucco_state(mem, actor, e.instance_id, e.name_hash, c))
        g_cucco_scratch[cucco_count++] = c;
    }
  });

  slot.actors.reset();
  slot.actor_count = 0;
  slot.actor_bb.reset();
  slot.cuccos.reset();
  slot.cucco_count = 0;
  slot.have_actors = true;
  slot.actors_truncated = truncated;

  if (actor_count > 0) {
    slot.actors = MemfileBuf::alloc_array<MemfileActor>(pool, actor_count);
    if (!slot.actors)
      return false;
    std::memcpy(slot.actors.data(), g_actor_scratch.data(), actor_count * sizeof(MemfileActor));
    slot.actor_count = actor_count;
  }
  if (bb_at > 0) {
    slot.actor_bb = MemfileBuf::alloc(pool, bb_at);
    if (!slot.actor_bb)
      return false;
    std::memcpy(slot.actor_bb.data(), g_actor_bb_scratch.data(), bb_at);
  }
  if (cucco_count > 0) {
    slot.cuccos = MemfileBuf::alloc_array<MemfileCucco>(pool, cucco_count);
    if (!slot.cuccos)
      return false;
    std::memcpy(slot.cuccos.data(), g_cucco_scratch.data(), cucco_count * sizeof(MemfileCucco));
    slot.cucco_count = cucco_count;
  }
  return true;
}

void restore_actors_pass(const MemfileSlot& slot, bool first, bool last) noexcept {
  if (!slot.have_actors)
    return;
  const auto env = game::active_env();
  if (!env.valid())
    return;
  auto& mem = *env.mem;

  const uptr link = game::link_actor();
  const auto* saved_actors = slot.actors ? slot.actors.as<MemfileActor>() : nullptr;
  const auto* saved_cuccos = slot.cuccos ? slot.cuccos.as<MemfileCucco>() : nullptr;

  walk_actor_tree(env, [&](uptr actor) {
    if (actor == link)
      return;
    auto id = game::actor_instance_id(actor);
    if (!id.has_value())
      return;

    FixedString<64> name{};
    auto name_ptr = mem.read_ptr(actor + kActorName);
    if (!name_ptr || !read_cstr(mem, *name_ptr, name))
      return;
    const u32 nh = fnv1a_str(name.view());

    const MemfileActor* match = nullptr;
    if (saved_actors) {
      for (u32 i = 0; i < slot.actor_count; ++i) {
        if (saved_actors[i].instance_id == *id &&
            (saved_actors[i].name_hash == 0 || saved_actors[i].name_hash == nh)) {
          match = &saved_actors[i];
          break;
        }
      }
    }

    if (!match) {
      // Dead-enemy deletion: if an enemy within dead radius wasn't present at save time, remove it.
      if (first && !slot.actors_truncated && is_enemy_name(name.view()) && slot.have_pos &&
          env.build->actor_request_delete) {
        std::array<f32, 3> apos{};
        if (mem.read_bytes(actor + kActorPos, {reinterpret_cast<u8*>(apos.data()), 12})) {
          const f32 dx = apos[0] - static_cast<f32>(slot.x);
          const f32 dy = apos[1] - static_cast<f32>(slot.y);
          const f32 dz = apos[2] - static_cast<f32>(slot.z);
          if (dx * dx + dy * dy + dz * dz <= kActorDeadRadiusSq) {
            game::call_game<void(uptr, u32)>(env.main_base, env.build->actor_request_delete, actor,
                                             u32{0});
          }
        }
      }
      return;
    }

    if ((match->flags & kActorFDead) != 0) {
      if (first && env.build->actor_request_delete) {
        game::call_game<void(uptr, u32)>(env.main_base, env.build->actor_request_delete, actor,
                                         u32{0});
      }
      return;
    }

    // Restore transform (via actor_force_set_pos when PhysicsComponent exists, else direct write).
    if (finite_vec3(match->pos) && finite_mat33(match->rot)) {
      if (uptr phys = actor_component(mem, actor, kCompPhysics, 0x20u, platform::MemPerm::ReadWrite);
          phys && env.build->actor_force_set_pos) {
        (void)game::call_game<bool(uptr, const f32*, const f32*, bool)>(
            env.main_base, env.build->actor_force_set_pos, phys, match->pos.data(),
            match->rot.data(), true);
      } else {
        (void)mem.write_bytes(actor + kActorPos, {reinterpret_cast<const u8*>(match->pos.data()), 12});
        (void)mem.write_bytes(actor + kActorRot, {reinterpret_cast<const u8*>(match->rot.data()), 36});
      }
    }

    // Restore HP.
    if ((match->flags & kActorFLife) != 0) {
      uptr cur_hp = 0, max_hp = 0;
      if (actor_life_addrs(env, actor, cur_hp, max_hp, true)) {
        (void)mem.write<i32>(cur_hp, match->life);
        if (match->max_life > 0)
          (void)mem.write<i32>(max_hp, match->max_life);
      }
    }

    // Restore Blackboard primitive pool on first & last pass.
    if ((first || last) && (match->flags & kActorFBb) != 0 && slot.actor_bb &&
        match->bb_off <= slot.actor_bb.size() &&
        match->bb_len <= slot.actor_bb.size() - match->bb_off) {
      if (uptr bb = actor_blackboard(mem, actor)) {
        (void)restore_bb_blob(bb, {slot.actor_bb.data() + match->bb_off, match->bb_len});
      }
    }

    // Restore Cucco state on last pass.
    if (last && saved_cuccos && is_cucco_name(name.view())) {
      for (u32 i = 0; i < slot.cucco_count; ++i) {
        if (saved_cuccos[i].instance_id == *id &&
            (saved_cuccos[i].name_hash == 0 || saved_cuccos[i].name_hash == nh)) {
          restore_cucco_state(env, actor, saved_cuccos[i]);
          break;
        }
      }
    }
  });
}

bool capture_held_actor(MemfileSlot& slot, MemfilePool& pool) noexcept {
  slot.held.clear();
  const auto env = game::active_env();
  if (!env.valid())
    return true;
  auto& mem = *env.mem;

  const uptr link = game::link_actor();
  if (!link)
    return true;
  const uptr lifter =
      actor_component(mem, link, kCompLifter, kLifterState + 4u, platform::MemPerm::Read);
  if (!lifter)
    return true;
  auto lst = mem.read<u32>(lifter + kLifterState);
  if (!lst || (*lst & ~1u) != 2u)
    return true;
  const uptr target = handle_actor_from_link(env, lifter + kLifterTargetLink);
  if (!target || target == link)
    return true;
  if (mem.read<u32>(target + kActorState).value_or(7u) >= 7u)
    return true;

  FixedString<64> name{};
  auto name_ptr = mem.read_ptr(target + kActorName);
  if (!name_ptr || !read_cstr(mem, *name_ptr, name))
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
  (void)mem.read_bytes(target + kActorPos, {reinterpret_cast<u8*>(h.pos.data()), 12});
  (void)mem.read_bytes(target + kActorRot, {reinterpret_cast<u8*>(h.rot.data()), 36});

  uptr cur_hp = 0, max_hp = 0;
  if (actor_life_addrs(env, target, cur_hp, max_hp, false)) {
    h.flags |= kHeldFLife;
    h.life = mem.read<i32>(cur_hp).value_or(0);
    h.max_life = mem.read<i32>(max_hp).value_or(0);
  }

  u32 own_len = 0;
  if (capture_bb_blob(actor_own_blackboard(mem, target), g_held_bb_scratch, own_len) &&
      own_len > 0) {
    h.actor_bb = MemfileBuf::alloc(pool, own_len);
    if (!h.actor_bb)
      return false;
    std::memcpy(h.actor_bb.data(), g_held_bb_scratch.data(), own_len);
  }
  u32 ai_len = 0;
  if (capture_bb_blob(actor_ai_blackboard(mem, target), g_held_bb_scratch, ai_len) && ai_len > 0) {
    h.ai_bb = MemfileBuf::alloc(pool, ai_len);
    if (!h.ai_bb)
      return false;
    std::memcpy(h.ai_bb.data(), g_held_bb_scratch.data(), ai_len);
  }

  if (is_cucco_name(name.view()) || is_cucco_name(pack.view())) {
    if (capture_cucco_state(mem, target, h.instance_id, h.name_hash, h.cucco))
      h.flags |= kHeldFCucco;
  }
  return true;
}

void cancel_held_restore() noexcept {
  if (g_held_state.spawn_handle)
    game::actor_spawn_cancel(g_held_state.spawn_handle);
  g_held_state = HeldRestoreState{};
}

void begin_held_restore(const MemfileSlot& slot) noexcept {
  cancel_held_restore();
  if (!slot.held.valid)
    return;
  g_held_state.phase = HeldRestoreState::Phase::Finding;
  g_held_state.frames = 0;
}

bool step_held_restore(const MemfileSlot& slot) noexcept {
  if (!slot.held.valid || g_held_state.phase == HeldRestoreState::Phase::Idle)
    return false;
  const auto env = game::active_env();
  if (!env.valid()) {
    cancel_held_restore();
    return false;
  }
  auto& mem = *env.mem;
  const uptr link = game::link_actor();
  if (!link) {
    cancel_held_restore();
    return false;
  }

  const auto& h = slot.held;
  ++g_held_state.frames;

  switch (g_held_state.phase) {
    case HeldRestoreState::Phase::Idle:
      return false;

    case HeldRestoreState::Phase::Finding: {
      uptr found = 0;
      if (h.instance_id != 0)
        found = game::actor_find_instance(h.instance_id);
      if (found) {
        g_held_state.target = found;
        g_held_state.phase = HeldRestoreState::Phase::Settling;
        g_held_state.frames = 0;
        return true;
      }
      if (g_held_state.frames >= kHeldFindFrames || h.instance_id == 0) {
        // Spawn a fresh copy if not found in the scene.
        const std::string_view pack(h.pack_name.data());
        if (!pack.empty() &&
            game::actor_spawn_handle(pack, Vec3{h.pos[0], h.pos[1], h.pos[2]}, 0.0f,
                                     g_held_state.spawn_handle)) {
          g_held_state.phase = HeldRestoreState::Phase::Spawning;
          g_held_state.frames = 0;
          return true;
        }
        cancel_held_restore();
        return false;
      }
      return true;
    }

    case HeldRestoreState::Phase::Spawning: {
      uptr spawned = 0;
      const auto res = game::actor_spawn_poll(g_held_state.spawn_handle, spawned);
      if (res == game::SpawnPollResult::Made && spawned) {
        g_held_state.target = spawned;
        g_held_state.phase = HeldRestoreState::Phase::Settling;
        g_held_state.frames = 0;
        return true;
      }
      if (res == game::SpawnPollResult::Failed || g_held_state.frames >= kHeldSpawnTimeout) {
        cancel_held_restore();
        return false;
      }
      return true;
    }

    case HeldRestoreState::Phase::Settling:
      if (g_held_state.frames < kHeldSettleFrames)
        return true;
      g_held_state.phase = HeldRestoreState::Phase::Binding;
      g_held_state.frames = 0;
      return true;

    case HeldRestoreState::Phase::Binding: {
      const uptr target = g_held_state.target;
      if (target) {
        if ((h.flags & kHeldFLife) != 0) {
          uptr cur_hp = 0, max_hp = 0;
          if (actor_life_addrs(env, target, cur_hp, max_hp, true))
            (void)mem.write<i32>(cur_hp, h.life);
        }
        if (h.actor_bb)
          (void)restore_bb_blob(actor_own_blackboard(mem, target), h.actor_bb.span());
        if (h.ai_bb)
          (void)restore_bb_blob(actor_ai_blackboard(mem, target), h.ai_bb.span());
        if ((h.flags & kHeldFCucco) != 0)
          restore_cucco_state(env, target, h.cucco);
        bind_held_actor(env, link, target);
      }
      g_held_state.phase = HeldRestoreState::Phase::ReapplyBb;
      g_held_state.frames = 0;
      return true;
    }

    case HeldRestoreState::Phase::ReapplyBb: {
      const uptr target = g_held_state.target;
      if (target) {
        if (h.actor_bb)
          (void)restore_bb_blob(actor_own_blackboard(mem, target), h.actor_bb.span());
        if (h.ai_bb)
          (void)restore_bb_blob(actor_ai_blackboard(mem, target), h.ai_bb.span());
      }
      if (g_held_state.frames >= kHeldReapplyBb) {
        g_held_state = HeldRestoreState{};
        return false;
      }
      return true;
    }
  }
  return false;
}

}  // namespace gz::features
