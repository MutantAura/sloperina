// Cucco state for memfiles: home position, the Kokko.action.interruptdrown stage and its frame
// counter, LandingWaterCount, model fade and CCT water contact; restored after a load by a
// per-frame drown job that enters InterruptDrown the way the game does and fast-forwards it.

#include <array>
#include <cstring>
#include <string_view>

#include "features/saves/memfile/actor_util.hpp"
#include "game/actors.hpp"
#include "platform/log.hpp"

namespace gz::features::memfile_detail {

namespace {

constexpr u32 kModelAlpha = 0x80u;
constexpr u32 kModelAlphaPrev = 0x84u;
constexpr u32 kModelFadeStep = 0x11Cu;
constexpr u32 kModelDirtyFlags = 0x120u;
constexpr u32 kModelFadeFlags = 0x128u;
constexpr u32 kModelFadeActive = 0x134u;
constexpr u32 kVisFadeFlags = 0xB0u;

// InterruptMgr (+0x3018) + 0xCB8: [[[bsa + it]] + 0x18] is the InterruptSeq AIController.
constexpr u32 kBsaInterruptSlot = 0x3CD0u;
// 0x400 skips the OriginalActionVerbArg filter, 0x100 forces a restart, 0x001 cancels the ActionSeq.
constexpr u16 kBsaVerbForceDirect = 0x501u;

constexpr i32 kDrownRestoreTimeout = 60;
constexpr usize kDrownJobsMax = 8;

// Kokko.action.interruptdrown.module SelectorGenericFrameCounter node indices.
constexpr u16 kNodeInWater = 35;
constexpr u16 kNodeLook = 125;
constexpr u16 kNodeJump = 77;
constexpr u16 kNodeJumpAir = 119;
constexpr u16 kNodeSink = 14;
constexpr u16 kNodeFadeIn = 18;
constexpr u16 kNodeLand = 31;
constexpr u16 kNoNode = 0xFFFFu;

struct DrownJob {
  bool active = false;
  uptr actor = 0;
  // Zeroed rather than MemfileCucco's defaults so the job table stays in .bss.
  MemfileCucco cucco{.active_node = 0, .air_val = 0.0f, .model_alpha = 0.0f};
  i32 frames = 0;
  bool lwc_set = false;
  bool logged_req = false;
  bool logged_enter = false;
};

constinit std::array<DrownJob, kDrownJobsMax> g_drown_jobs{};

constexpr usize kCuccoWatchMax = 4;
constexpr i32 kCuccoWatchFrames = 240;
constexpr f32 kCuccoWatchRadius = 15.0f;

struct CuccoWatch {
  bool active = false;
  uptr actor = 0;
  i32 frames = 0;
  u32 last_state = 0;
  u32 last_verb = 0;
  u8 last_force_ret = 0;
  bool logged_fade = false;
  std::array<f32, 3> last_pos{};
};

constinit std::array<CuccoWatch, kCuccoWatchMax> g_cucco_watches{};

u32 rd32(platform::IMemory& mem, uptr a, u32 fallback = 0) noexcept {
  return mem.read<u32>(a).value_or(fallback);
}

f32 rdf(platform::IMemory& mem, uptr a, f32 fallback = 0.0f) noexcept {
  return mem.read<f32>(a).value_or(fallback);
}

bool has_prefix_bytes(platform::IMemory& mem, uptr a, std::string_view prefix) noexcept {
  std::array<char, 64> buf{};
  if (prefix.size() > buf.size() || !mem.read_bytes(a, {reinterpret_cast<u8*>(buf.data()), prefix.size()}))
    return false;
  return std::string_view(buf.data(), prefix.size()) == prefix;
}

uptr actor_home_pos_addr(platform::IMemory& mem, uptr actor, bool write) noexcept {
  const auto perm = write ? MemPerm::ReadWrite : MemPerm::Read;
  if (!mem.is_mapped(actor + kActorHomePos, 12, perm) ||
      !mem.is_mapped(actor + kActorHomeFlags, 1, MemPerm::Read))
    return 0;
  uptr at = actor + kActorHomePos;
  if ((mem.read<u8>(actor + kActorHomeFlags).value_or(0) & 2u) != 0) {
    const uptr phys = actor_physics_comp(mem, actor);
    const uptr a = phys ? aptr(mem, phys + 0x20u) : 0;
    const uptr b = a ? aptr(mem, a + 0x180u) : 0;
    if (b && mem.is_mapped(b + 0x10u, 12, perm))
      at = b + 0x10u;
  }
  return at;
}

bool read_home_pos(platform::IMemory& mem, uptr actor, std::array<f32, 3>& out) noexcept {
  const uptr at = actor_home_pos_addr(mem, actor, false);
  return at && read_pod(mem, at, out) && finite_vec3(out);
}

// The actor's Kokko.action.interruptdrown AIControllerUnit, and its controller in `ctrl_out`.
uptr cucco_drown_unit(platform::IMemory& mem, uptr actor, uptr& ctrl_out) noexcept {
  ctrl_out = 0;
  const uptr bsa = actor_bsa_comp(mem, actor);
  const uptr holder = bsa ? ptr_to(mem, bsa + kBsaActionHolder, 0x88u, MemPerm::Read) : 0;
  const uptr ctrl = holder ? ptr_to(mem, holder + 0x80u, 0x200u, MemPerm::Read) : 0;
  if (!ctrl || mem.read_ptr(ctrl + 0x1F0u).value_or(0) != actor)
    return 0;
  const u32 n_defs = rd32(mem, ctrl + 0x168u);
  if (n_defs == 0 || n_defs > 0x15Eu)
    return 0;
  const uptr defs = ptr_to(mem, ctrl + 0x170u, n_defs * 8u, MemPerm::Read);
  if (!defs)
    return 0;
  uptr def = 0;
  for (u32 i = 0; i < n_defs && !def; ++i) {
    const uptr d = ptr_to(mem, defs + i * 8u, 0x18u, MemPerm::Read);
    const uptr file = d ? mem.read_ptr(d + 0x10u).value_or(0) : 0;
    if (!file || !mem.is_mapped(file, 0x80, MemPerm::Read) || !has_prefix_bytes(mem, file, "AIB "))
      continue;
    const u32 pool = rd32(mem, file + 0x24u);
    if (pool < 0x80u || pool > 0x1000000u || !mem.is_mapped(file + pool, 40, MemPerm::Read))
      continue;
    std::array<char, 40> name{};
    if (mem.read_bytes(file + pool, {reinterpret_cast<u8*>(name.data()), name.size()}) &&
        starts_ci(std::string_view(name.data(), name.size()), "Kokko.action.interruptdrown.module"))
      def = d;
  }
  if (!def)
    return 0;
  const u32 n_units = rd32(mem, ctrl + 0x18u);
  if (n_units == 0 || n_units > 64u)
    return 0;
  const uptr units = ptr_to(mem, ctrl + 0x20u, n_units * 0x18u, MemPerm::Read);
  for (u32 j = 0; units && j < n_units; ++j) {
    const uptr unit = aptr(mem, units + j * 0x18u);
    if (unit && mem.is_mapped(unit, 0x90, MemPerm::Read) &&
        mem.read_ptr(unit + 0x10u).value_or(0) == def) {
      ctrl_out = ctrl;
      return unit;
    }
  }
  return 0;
}

bool is_counter_node(platform::IMemory& mem, uptr node, uptr vt, uptr unit, u16 idx) noexcept {
  return node && (node & 7u) == 0 && mem.is_mapped(node, 0x60, MemPerm::ReadWrite) &&
         mem.read_ptr(node).value_or(0) == vt && mem.read_ptr(node + 8u).value_or(0) == unit &&
         mem.read<u16>(node + 0x1Cu).value_or(0xFFFFu) == idx;
}

// The unit's SelectorGenericFrameCounter node `idx`: from its node array, else found by scanning
// the memory right after the unit.
uptr unit_counter_node(const game::GameEnv& env, uptr unit, u16 idx) noexcept {
  if (!unit)
    return 0;
  auto& mem = *env.mem;
  const uptr vt = env.main_base + env.build->frame_counter_node_vtable;
  const u32 n_nodes = rd32(mem, unit + 0x60u);
  if (idx < n_nodes && n_nodes <= 512u) {
    const uptr arr = aptr(mem, unit + 0x68u);
    const uptr node = arr ? mem.read_ptr(arr + idx * 8u).value_or(0) : 0;
    if (is_counter_node(mem, node, vt, unit, idx))
      return node;
  }
  usize span = 0x8000u;
  while (span >= 0x1000u && !mem.is_mapped(unit, span, MemPerm::Read))
    span /= 2u;
  if (span < 0x1000u)
    return 0;
  std::array<u64, 0x200> chunk{};
  for (usize off = 0; off < span; off += sizeof(chunk)) {
    const usize n = (span - off) < sizeof(chunk) ? (span - off) : sizeof(chunk);
    if (!mem.read_bytes(unit + off, {reinterpret_cast<u8*>(chunk.data()), n}))
      return 0;
    for (usize w = 0; w < n / 8u; ++w) {
      const uptr node = unit + off + w * 8u;
      if (chunk[w] == vt && is_counter_node(mem, node, vt, unit, idx))
        return node;
    }
  }
  return 0;
}

// The node is counting: the unit's leave bitmap (+0x88) hasn't marked it and its counter runs.
bool unit_node_counting(platform::IMemory& mem, uptr unit, uptr node, u16 idx) noexcept {
  if (!unit || !node || !mem.is_mapped(node, 0x60, MemPerm::Read))
    return false;
  const u32 bits = rd32(mem, unit + 0x80u);
  if (idx < bits && bits <= 512u) {
    const uptr bmp = mem.read_ptr(unit + 0x88u).value_or(0);
    if (bmp && (bmp & 3u) == 0) {
      if (auto word = mem.read<u32>(bmp + (idx >> 5) * 4u); word && (*word & (1u << (idx & 31u))))
        return false;
    }
  }
  if ((rd32(mem, node + 0x18u) & 2u) == 0)
    return false;
  return mem.read<u8>(node + 0x1Eu).value_or(0) == mem.read<u8>(node + 0x58u).value_or(1);
}

// The module's local Blackboard (LandingWaterCount, IsForceWarp): [unit + 0x20], else [ctrl + 0x1F8].
uptr unit_local_blackboard(platform::IMemory& mem, uptr unit, uptr ctrl, bool write) noexcept {
  const auto perm = write ? MemPerm::ReadWrite : MemPerm::Read;
  if (const uptr ubb = unit ? ptr_to(mem, unit + 0x20u, kBbStructLen, perm) : 0)
    return ubb;
  return ctrl ? ptr_to(mem, ctrl + 0x1F8u, kBbStructLen, perm) : 0;
}

uptr actor_model_comp(platform::IMemory& mem, uptr actor, bool write) noexcept {
  return comp_at(mem, actor, kCompModel, 0x140u, write ? MemPerm::ReadWrite : MemPerm::Read);
}

uptr actor_vis_flags_addr(platform::IMemory& mem, uptr actor, bool write) noexcept {
  const uptr vis = comp_at(mem, actor, kCompVis, kVisFadeFlags + 1u, write ? MemPerm::ReadWrite : MemPerm::Read);
  return vis ? vis + kVisFadeFlags : 0;
}

void capture_model_fade(platform::IMemory& mem, uptr actor, MemfileCucco& c, bool in_drown) noexcept {
  const uptr model = actor_model_comp(mem, actor, false);
  if (!model)
    return;
  const f32 alpha = rdf(mem, model + kModelAlpha, 1.0f);
  const f32 step = rdf(mem, model + kModelFadeStep);
  const u32 fflags = rd32(mem, model + kModelFadeFlags);
  const u8 active = mem.read<u8>(model + kModelFadeActive).value_or(0);
  const uptr vis_p = actor_vis_flags_addr(mem, actor, false);
  const u8 vflags = vis_p ? mem.read<u8>(vis_p).value_or(0) : 0;
  if (!(alpha >= 0.0f && alpha <= 1.0f))
    return;
  // The normal LOD spawn fade-in (bit 0x04, not active) on a Cucco that isn't drowning is ignored.
  const bool out_or_hidden = (fflags & 0x08u) || active || (vflags & 0x30u);
  const bool fading_any = out_or_hidden || alpha < 0.999f || (fflags & 0x0Cu);
  if (in_drown ? fading_any : out_or_hidden) {
    c.flags |= kCuccoFFade;
    c.model_alpha = alpha;
    c.model_fade_step = (step > 0.0f && step <= 1.0f) ? step : (1.0f / 6.0f);
    c.model_fade_flags = fflags;
    c.model_fade_active = active;
    c.model_vis_flags = vflags;
  }
}

// CCT WaterContactInfo: [[[[comps + 0x50] + 0x20] + 0x10] + 0x08] + 0x38.
uptr actor_water_contact_info(platform::IMemory& mem, uptr actor, bool write) noexcept {
  const uptr phys = comp_at(mem, actor, kCompPhysics, 0x28u, MemPerm::Read);
  const uptr p20 = phys ? aptr(mem, phys + 0x20u) : 0;
  const uptr cct = p20 ? aptr(mem, p20 + 0x10u) : 0;
  const uptr c8 = cct ? aptr(mem, cct + 0x08u) : 0;
  return c8 ? ptr_to(mem, c8 + 0x38u, 0x1D2u, write ? MemPerm::ReadWrite : MemPerm::Read) : 0;
}

void capture_water_contact(platform::IMemory& mem, uptr actor, MemfileCucco& out) noexcept {
  const uptr wi = actor_water_contact_info(mem, actor, false);
  if (!wi)
    return;
  const u16 f1d0 = mem.read<u16>(wi + 0x1D0u).value_or(0);
  const u8 f190 = mem.read<u8>(wi + 0x190u).value_or(0);
  f32 depth = rdf(mem, wi + 0x120u);
  if (depth != depth || depth < -1e6f || depth > 1e6f)
    depth = 0.0f;
  if ((out.flags & kCuccoFDrown) || (f1d0 & 1u) || (f190 & 1u)) {
    out.water_1d0 = f1d0;
    out.water_190 = f190;
    out.water_depth = depth;
    out.flags |= kCuccoFWater;
  }
}

// Kokko.action.interruptdrown Enter sets IsForceWarp = !IsSafeLandedFromDrown: early stages
// (IN_WATER/LOOK/JUMP) want it clear so the jump loop runs; SINK/FADE_IN/LAND want it set.
bool cucco_want_force_warp(const MemfileCucco& c) noexcept {
  if (c.active_node == kNodeSink || c.active_node == kNodeFadeIn || c.active_node == kNodeLand)
    return true;
  if (c.active_node == kNoNode)
    return cucco_fade_active(c);
  return false;
}

void cucco_prep_drown_enter(platform::IMemory& mem, uptr actor, const MemfileCucco& c) noexcept {
  if (const uptr own_bb = actor_own_blackboard(mem, actor))
    (void)bb_write_bool(mem, own_bb, "IsSafeLandedFromDrown", cucco_want_force_warp(c) ? 0u : 1u);
}

bool aib_file_has_name(platform::IMemory& mem, uptr file, std::string_view needle) noexcept {
  if (!file || !mem.is_mapped(file, 0x80, MemPerm::Read) || !has_prefix_bytes(mem, file, "AIB "))
    return false;
  const u32 pool = rd32(mem, file + 0x24u);
  const u32 fn_off = rd32(mem, file + 0x08u);
  const std::array<u32, 2> offs = {pool, (fn_off && fn_off < 0x100000u) ? pool + fn_off : 0u};
  for (const u32 off : offs) {
    if (off < 0x80u || off > 0x1000000u)
      continue;
    const usize span = mem.is_mapped(file + off, 96, MemPerm::Read)   ? 96u
                       : mem.is_mapped(file + off, 32, MemPerm::Read) ? 32u
                                                                       : 0u;
    std::array<char, 96> buf{};
    if (!span || !mem.read_bytes(file + off, {reinterpret_cast<u8*>(buf.data()), span}))
      continue;
    usize len = 0;
    while (len < span && buf[len])
      ++len;
    const std::string_view name(buf.data(), len);
    for (usize i = 0; i < len; ++i) {
      if (starts_ci(name.substr(i), needle))
        return true;
    }
  }
  return false;
}

// An AIController's AINB name, through its root unit ([[ctrl+0x20]] -> +0x10 def -> +0x10 file)
// or its definitions (ctrl+0x168/+0x170).
bool ai_wrapper_has_name(platform::IMemory& mem, uptr wrapper, std::string_view needle) noexcept {
  if (!wrapper || (wrapper & 7u) || !mem.is_mapped(wrapper, 0x1B0, MemPerm::ReadWrite))
    return false;
  const uptr ptr = aptr(mem, wrapper + 0x20u);
  const uptr unit = ptr ? aptr(mem, ptr) : 0;
  const uptr def = unit ? ptr_to(mem, unit + 0x10u, 0x18u, MemPerm::Read) : 0;
  const uptr file = def ? aptr(mem, def + 0x10u) : 0;
  if (aib_file_has_name(mem, file, needle))
    return true;
  const u32 n_defs = rd32(mem, wrapper + 0x168u);
  if (n_defs == 0 || n_defs > 0x15Eu)
    return false;
  const uptr defs = ptr_to(mem, wrapper + 0x170u, n_defs * 8u, MemPerm::Read);
  for (u32 i = 0; defs && i < n_defs; ++i) {
    const uptr d = ptr_to(mem, defs + i * 8u, 0x18u, MemPerm::Read);
    if (d && aib_file_has_name(mem, aptr(mem, d + 0x10u), needle))
      return true;
  }
  return false;
}

uptr bsa_interruptseq_ctrl(platform::IMemory& mem, uptr actor, uptr bsa) noexcept {
  const uptr p1 = bsa ? aptr(mem, bsa + kBsaInterruptSlot) : 0;
  const uptr p2 = p1 ? ptr_to(mem, p1, 0x20u, MemPerm::Read) : 0;
  const uptr w = p2 ? aptr(mem, p2 + 0x18u) : 0;
  if (ai_wrapper_has_name(mem, w, "interruptseq"))
    return w;
  if (w && mem.is_mapped(w, 0x200, MemPerm::ReadWrite) && mem.read_ptr(w + 0x1F0u).value_or(0) == actor)
    return w;
  return 0;
}

// Enters InterruptDrown (0x9D) through InterruptSeq, as the game does: water contact is faked for
// one AIController tick of InterruptSeq, then put back. Falls back to a direct setActionVerb.
// `via_out`: 1 entered through InterruptSeq, 2 the direct request.
int cucco_trigger_drown_interrupt(const game::GameEnv& env, uptr actor, uptr bsa,
                                  const MemfileCucco& c, int& via_out) noexcept {
  auto& mem = *env.mem;
  via_out = 0;
  cucco_prep_drown_enter(mem, actor, c);
  const uptr intseq = bsa ? bsa_interruptseq_ctrl(mem, actor, bsa) : 0;
  const uptr phys = comp_at(mem, actor, kCompPhysics, 0x28u, MemPerm::Read);
  const uptr p20 = phys ? ptr_to(mem, phys + 0x20u, 0x18u, MemPerm::Read) : 0;
  if (intseq && p20) {
    uptr winfo = 0, water = 0;
    u16 orig_1d0 = 0;
    u8 orig_190 = 0;
    f32 orig_depth = 0.0f, orig_f78 = 0.0f, orig_f38 = 0.0f;
    bool armed = false;

    const uptr cct = aptr(mem, p20 + 0x10u);
    if (cct && mem.is_mapped(cct + 0x08u, 8, MemPerm::Read)) {
      const uptr c8 = aptr(mem, cct + 0x08u);
      const uptr wi = c8 ? ptr_to(mem, c8 + 0x38u, 0x1D2u, MemPerm::ReadWrite) : 0;
      if (wi) {
        winfo = wi;
        orig_1d0 = mem.read<u16>(wi + 0x1D0u).value_or(0);
        orig_190 = mem.read<u8>(wi + 0x190u).value_or(0);
        orig_depth = rdf(mem, wi + 0x120u);
        (void)mem.write<u16>(wi + 0x1D0u, static_cast<u16>(orig_1d0 | 1u));
        (void)mem.write<u8>(wi + 0x190u, static_cast<u8>(orig_190 | 1u));
        (void)mem.write<f32>(wi + 0x120u, 100.0f);
        armed = true;
      }
    } else if (mem.is_mapped(p20, 0x198, MemPerm::Read)) {
      const uptr body = ptr_to(mem, p20 + 0x190u, 0x218u, MemPerm::Read);
      const uptr w = body ? ptr_to(mem, body + 0x210u, 0x7Cu, MemPerm::ReadWrite) : 0;
      if (w) {
        const f32 body_y = rdf(mem, body + 0x9Cu);
        water = w;
        orig_f78 = rdf(mem, w + 0x78u);
        orig_f38 = rdf(mem, w + 0x38u);
        (void)mem.write<f32>(w + 0x78u, 1.0f);
        (void)mem.write<f32>(w + 0x38u, body_y + 100.0f);
        armed = true;
      }
    }

    if (armed) {
      // Clear slot 0's "already requested this frame" so the interrupt's verb request isn't rejected.
      if (const uptr slot0 = ptr_to(mem, bsa + kBsaActionSlots, kBsaSlotFlags + 1u, MemPerm::ReadWrite)) {
        const u8 f = mem.read<u8>(slot0 + kBsaSlotFlags).value_or(0);
        (void)mem.write<u8>(slot0 + kBsaSlotFlags, static_cast<u8>(f & ~2u));
      }
      // Clear "forbid interrupt" (bit 3) on the current verb's flag entry for this tick.
      const u32 sv = bsa_slot0_verb(mem, bsa);
      uptr vflag_p = 0;
      u8 orig_vflag = 0;
      if (sv < 282u && mem.is_mapped(bsa + 0x4B0u + sv * 16u + 9u, 1, MemPerm::ReadWrite)) {
        vflag_p = bsa + 0x4B0u + sv * 16u + 9u;
        orig_vflag = mem.read<u8>(vflag_p).value_or(0);
        if (orig_vflag & 8u)
          (void)mem.write<u8>(vflag_p, static_cast<u8>(orig_vflag & ~8u));
        else
          vflag_p = 0;
      }
      f32 dt0 = 1.0f / 60.0f, dt1 = 1.0f / 60.0f;
      const f32 a = rdf(mem, bsa + 0x38u), b = rdf(mem, bsa + 0x3Cu);
      if (a == a && a > 0.0f && a < 10.0f)
        dt0 = a;
      if (b == b && b > 0.0f && b < 10.0f)
        dt1 = b;

      game::call_game<void(uptr, f32, f32)>(env.main_base, env.build->ai_controller_update, intseq,
                                            dt0, dt1);

      if (vflag_p)
        (void)mem.write<u8>(vflag_p, orig_vflag);
      if (winfo) {
        (void)mem.write<u16>(winfo + 0x1D0u, orig_1d0);
        (void)mem.write<u8>(winfo + 0x190u, orig_190);
        (void)mem.write<f32>(winfo + 0x120u, orig_depth);
      } else if (water) {
        (void)mem.write<f32>(water + 0x78u, orig_f78);
        (void)mem.write<f32>(water + 0x38u, orig_f38);
      }
      if (bsa_slot0_verb(mem, bsa) == kActionVerbDrown) {
        via_out = 1;
        return 0;
      }
    }
  }
  via_out = 2;
  return bsa_request_verb(env, bsa, kActionVerbDrown, 0, kBsaVerbForceDirect);
}

void set_counter_elapsed(platform::IMemory& mem, uptr node, f32 val) noexcept {
  if (node && mem.is_mapped(node + 0x20u, 4, MemPerm::ReadWrite))
    (void)mem.write<f32>(node + 0x20u, val);
}

void step_drown_job(const game::GameEnv& env, DrownJob& j) noexcept {
  auto& mem = *env.mem;
  if (!actor_mapped(mem, j.actor)) {
    j.active = false;
    return;
  }
  const u32 state = actor_state(mem, j.actor);
  if (state >= game::kActorStateDead) {
    j.active = false;
    return;
  }
  if (++j.frames > kDrownRestoreTimeout) {
    platform::log_printf("memfiles: drown_job timeout %#lx want=%u verb=%#x slot0=%#x state=%u",
                         static_cast<unsigned long>(j.actor), j.cucco.active_node,
                         actor_cur_verb(mem, j.actor), bsa_slot0_verb(mem, actor_bsa_comp(mem, j.actor)),
                         state);
    j.active = false;
    return;
  }
  // A distance-paused or waking Cucco (state 5/6) must reach 4 before verb requests are spent.
  if (state != 4u)
    return;
  uptr ctrl = 0;
  const uptr unit = cucco_drown_unit(mem, j.actor, ctrl);
  if (!unit || !ctrl)
    return;
  const uptr bsa = actor_bsa_comp(mem, j.actor);
  const u32 cur_verb = bsa ? rd32(mem, bsa + kBsaCurVerb) : 0u;
  if (cur_verb != kActionVerbDrown) {
    // InterruptSeq switched slot 0 last frame: give +0x54 a tick to confirm it.
    if (bsa_slot0_verb(mem, bsa) == kActionVerbDrown && j.frames < 4)
      return;
    if (j.frames <= 20) {
      int via = 0;
      const int rc = cucco_trigger_drown_interrupt(env, j.actor, bsa, j.cucco, via);
      if (!j.logged_req) {
        j.logged_req = true;
        platform::log_printf("memfiles: drown_job req %#lx node=%u ctr=%.1f lwc=%d verb=%#x slot0=%#x via=%d rc=%d",
                             static_cast<unsigned long>(j.actor), j.cucco.active_node,
                             static_cast<double>(j.cucco.counter_val), j.cucco.landing_water_count,
                             cur_verb, bsa_slot0_verb(mem, bsa), via, rc);
      }
    }
    return;
  }
  if (!j.logged_enter) {
    j.logged_enter = true;
    platform::log_printf("memfiles: drown_job entered %#lx want=%u ctr=%.1f lwc=%d (+%df)",
                         static_cast<unsigned long>(j.actor), j.cucco.active_node,
                         static_cast<double>(j.cucco.counter_val), j.cucco.landing_water_count, j.frames);
  }
  // A Cucco held out of water keeps its water contact frozen until dropped: keep the saved one on
  // while entering and fast-forwarding.
  restore_water_contact(mem, j.actor, j.cucco);

  const uptr local_bb = unit_local_blackboard(mem, unit, ctrl, true);
  const u16 want = j.cucco.active_node;
  if (want == kNoNode) {
    if (cucco_fade_active(j.cucco))
      restore_model_fade(mem, j.actor, j.cucco);
    j.active = false;
    return;
  }

  const auto node = [&](u16 idx) noexcept { return unit_counter_node(env, unit, idx); };
  const auto counting = [&](uptr n, u16 idx) noexcept { return n && unit_node_counting(mem, unit, n, idx); };
  const uptr n35 = node(kNodeInWater), n125 = node(kNodeLook), n77 = node(kNodeJump);
  const uptr n14 = node(kNodeSink), n18 = node(kNodeFadeIn), n31 = node(kNodeLand);
  const auto set_lwc = [&]() noexcept {
    if (local_bb && !j.lwc_set) {
      (void)bb_write_s32(mem, local_bb, "LandingWaterCount", j.cucco.landing_water_count);
      j.lwc_set = true;
    }
  };

  if (want == kNodeInWater) {
    if (counting(n35, kNodeInWater)) {
      set_counter_elapsed(mem, n35, j.cucco.counter_val);
      j.active = false;
    }
    return;
  }
  if (want == kNodeLook) {
    if (counting(n35, kNodeInWater))
      set_counter_elapsed(mem, n35, 30.0f);
    if (counting(n125, kNodeLook)) {
      set_counter_elapsed(mem, n125, j.cucco.counter_val);
      j.active = false;
    }
    return;
  }
  if (want == kNodeJump) {
    if (counting(n35, kNodeInWater))
      set_counter_elapsed(mem, n35, 30.0f);
    if (counting(n125, kNodeLook)) {
      set_lwc();
      set_counter_elapsed(mem, n125, 120.0f);
    }
    if (counting(n77, kNodeJump)) {
      set_lwc();
      set_counter_elapsed(mem, n77, j.cucco.counter_val);
      const uptr n119 = node(kNodeJumpAir);
      if (counting(n119, kNodeJumpAir)) {
        if (j.cucco.air_val >= 0.0f)
          set_counter_elapsed(mem, n119, j.cucco.air_val);
        else if (j.cucco.counter_val >= 10.0f)
          set_counter_elapsed(mem, n119, 10.0f);
      }
      j.active = false;
    }
    return;
  }

  // SINK, FADE_IN or LAND: skip the jump loop through IsForceWarp and LandingWaterCount = 4.
  if (local_bb) {
    (void)bb_write_bool(mem, local_bb, "IsForceWarp", 1u);
    (void)bb_write_s32(mem, local_bb, "LandingWaterCount", 4);
  }
  if (counting(n35, kNodeInWater))
    set_counter_elapsed(mem, n35, 30.0f);
  if (counting(n125, kNodeLook))
    set_counter_elapsed(mem, n125, 120.0f);
  if (counting(n77, kNodeJump))
    set_counter_elapsed(mem, n77, 600.0f);

  if (want == kNodeSink) {
    if (counting(n14, kNodeSink)) {
      set_counter_elapsed(mem, n14, j.cucco.counter_val);
      restore_model_fade(mem, j.actor, j.cucco);
      j.active = false;
    }
    return;
  }
  if (counting(n14, kNodeSink))
    set_counter_elapsed(mem, n14, 60.0f);
  if (want == kNodeFadeIn) {
    if (counting(n18, kNodeFadeIn)) {
      set_counter_elapsed(mem, n18, j.cucco.counter_val);
      restore_model_fade(mem, j.actor, j.cucco);
      j.active = false;
    }
    return;
  }
  if (counting(n18, kNodeFadeIn))
    set_counter_elapsed(mem, n18, 10.0f);
  if (want == kNodeLand && counting(n31, kNodeLand)) {
    set_counter_elapsed(mem, n31, j.cucco.counter_val);
    restore_model_fade(mem, j.actor, j.cucco);
    j.active = false;
  }
}

}  // namespace

bool is_cucco_name(std::string_view name) noexcept {
  return name.starts_with("Animal_Cucco") || name.starts_with("Animal_SuperCucco");
}

bool write_home_pos(platform::IMemory& mem, uptr actor, const std::array<f32, 3>& pos) noexcept {
  if (!finite_vec3(pos))
    return false;
  const uptr at = actor_home_pos_addr(mem, actor, true);
  return at && write_pod(mem, at, pos);
}

bool cucco_fade_active(const MemfileCucco& c) noexcept {
  return (c.flags & kCuccoFFade) != 0 &&
         (c.model_alpha < 0.999f || (c.model_fade_flags & 0x0Cu) || c.model_fade_active ||
          (c.model_vis_flags & 0x30u));
}

void restore_model_fade(platform::IMemory& mem, uptr actor, const MemfileCucco& c) noexcept {
  if ((c.flags & kCuccoFFade) == 0 || !(c.model_alpha >= 0.0f && c.model_alpha <= 1.0f))
    return;
  const uptr model = actor_model_comp(mem, actor, true);
  if (!model)
    return;
  const f32 step = (c.model_fade_step > 0.0f && c.model_fade_step <= 1.0f) ? c.model_fade_step : (1.0f / 6.0f);
  (void)mem.write<f32>(model + kModelAlpha, c.model_alpha);
  (void)mem.write<f32>(model + kModelAlphaPrev, c.model_alpha);
  (void)mem.write<f32>(model + kModelFadeStep, step);
  const u32 fflags = rd32(mem, model + kModelFadeFlags);
  (void)mem.write<u32>(model + kModelFadeFlags, (fflags & ~0x40CCu) | (c.model_fade_flags & 0x40CCu));
  (void)mem.write<u32>(model + kModelDirtyFlags, rd32(mem, model + kModelDirtyFlags) | 0x2500u);
  (void)mem.write<u8>(model + kModelFadeActive, c.model_fade_active);
  if (const uptr vis_p = actor_vis_flags_addr(mem, actor, true)) {
    const u8 cur = mem.read<u8>(vis_p).value_or(0);
    (void)mem.write<u8>(vis_p, static_cast<u8>((cur & ~0x30u) | (c.model_vis_flags & 0x30u)));
  }
}

void restore_water_contact(platform::IMemory& mem, uptr actor, const MemfileCucco& c) noexcept {
  if ((c.flags & kCuccoFWater) == 0)
    return;
  const uptr wi = actor_water_contact_info(mem, actor, true);
  if (!wi)
    return;
  (void)mem.write<u16>(wi + 0x1D0u, c.water_1d0);
  (void)mem.write<u8>(wi + 0x190u, c.water_190);
  if (c.water_depth == c.water_depth && c.water_depth > -1e6f && c.water_depth < 1e6f)
    (void)mem.write<f32>(wi + 0x120u, c.water_depth);
}

bool capture_cucco_state(const game::GameEnv& env, uptr actor, u64 instance_id, u32 name_hash,
                         MemfileCucco& out) noexcept {
  auto& mem = *env.mem;
  out = MemfileCucco{};
  out.instance_id = instance_id;
  out.name_hash = name_hash;
  out.active_node = kNoNode;
  out.air_val = -1.0f;
  if (read_home_pos(mem, actor, out.home_pos))
    out.flags |= kCuccoFHome;

  uptr ctrl = 0;
  const uptr unit = cucco_drown_unit(mem, actor, ctrl);
  if (unit && ctrl) {
    static constexpr std::array<u16, 6> kOrder = {kNodeSink, kNodeFadeIn, kNodeLand,
                                                  kNodeJump, kNodeLook,   kNodeInWater};
    const bool in_drown = actor_cur_verb(mem, actor) == kActionVerbDrown;
    for (const u16 idx : kOrder) {
      const uptr n = unit_counter_node(env, unit, idx);
      if (n && unit_node_counting(mem, unit, n, idx)) {
        const f32 val = rdf(mem, n + 0x20u, -1.0f);
        if (val == val && val >= 0.0f && val < 10000.0f) {
          out.active_node = idx;
          out.counter_val = val;
          out.flags |= kCuccoFDrown;
          break;
        }
      }
    }
    if (in_drown)
      out.flags |= kCuccoFDrown;
    if (out.active_node == kNodeJump) {
      const uptr air = unit_counter_node(env, unit, kNodeJumpAir);
      if (air && unit_node_counting(mem, unit, air, kNodeJumpAir)) {
        const f32 aval = rdf(mem, air + 0x20u, -1.0f);
        if (aval == aval && aval >= 0.0f && aval < 1000.0f)
          out.air_val = aval;
      }
    }
    if (const uptr local_bb = unit_local_blackboard(mem, unit, ctrl, false)) {
      i32 lwc = 0;
      if (bb_read_s32(mem, local_bb, "LandingWaterCount", lwc))
        out.landing_water_count = lwc;
    }
  }
  capture_model_fade(mem, actor, out, (out.flags & kCuccoFDrown) != 0);
  capture_water_contact(mem, actor, out);
  if (out.flags & (kCuccoFDrown | kCuccoFFade))
    platform::log_printf("memfile save: cucco id=%#lx flags=%#x node=%u ctr=%.1f lwc=%d alpha=%.2f fflags=%#x fact=%u vflags=%#x w=(%#x,%#x,%.2f)",
                         static_cast<unsigned long>(instance_id), out.flags, out.active_node,
                         static_cast<double>(out.counter_val), out.landing_water_count,
                         static_cast<double>(out.model_alpha), out.model_fade_flags, out.model_fade_active,
                         out.model_vis_flags, out.water_1d0, out.water_190, static_cast<double>(out.water_depth));
  return out.flags != 0;
}

void queue_drown_job(const game::GameEnv& env, uptr actor, const MemfileCucco& c) noexcept {
  if (!actor || (c.flags & kCuccoFDrown) == 0)
    return;
  for (const auto& j : g_drown_jobs) {
    if (j.active && j.actor == actor)
      return;
  }
  for (auto& j : g_drown_jobs) {
    if (j.active)
      continue;
    j = DrownJob{};
    j.active = true;
    j.actor = actor;
    j.cucco = c;
    auto& mem = *env.mem;
    // A Cucco restored in water can enter InterruptDrown on its own before the trigger runs.
    cucco_prep_drown_enter(mem, actor, c);
    if (actor_state(mem, actor) == 4u) {
      const uptr bsa = actor_bsa_comp(mem, actor);
      const u32 cur_verb = bsa ? rd32(mem, bsa + kBsaCurVerb) : 0u;
      if (bsa && cur_verb != kActionVerbDrown) {
        int via = 0;
        const int rc = cucco_trigger_drown_interrupt(env, actor, bsa, c, via);
        j.logged_req = true;
        platform::log_printf("memfiles: drown_job req %#lx node=%u ctr=%.1f lwc=%d verb=%#x slot0=%#x via=%d rc=%d",
                             static_cast<unsigned long>(actor), c.active_node,
                             static_cast<double>(c.counter_val), c.landing_water_count,
                             cur_verb, bsa_slot0_verb(mem, bsa), via, rc);
      }
    }
    return;
  }
}

void step_drown_jobs(const game::GameEnv& env) noexcept {
  for (auto& j : g_drown_jobs) {
    if (j.active)
      step_drown_job(env, j);
  }
}

void clear_drown_jobs() noexcept {
  for (auto& j : g_drown_jobs)
    j = DrownJob{};
  for (auto& w : g_cucco_watches)
    w = CuccoWatch{};
}

u32 actor_cur_verb(platform::IMemory& mem, uptr actor) noexcept {
  const uptr bsa = actor_bsa_comp(mem, actor);
  return bsa ? rd32(mem, bsa + kBsaCurVerb) : 0u;
}

u32 bsa_slot0_verb(platform::IMemory& mem, uptr bsa) noexcept {
  const uptr slot0 = bsa ? ptr_to(mem, bsa + kBsaActionSlots, 0x50u, MemPerm::Read) : 0;
  if (!slot0)
    return 0;
  const u32 v28 = rd32(mem, slot0 + 0x28u);
  return v28 == 0x11Au ? rd32(mem, slot0 + 0x4Cu) : v28;
}

f32 actor_model_alpha(platform::IMemory& mem, uptr actor) noexcept {
  const uptr model = actor_model_comp(mem, actor, false);
  return model ? rdf(mem, model + kModelAlpha, 1.0f) : 1.0f;
}

void watch_nearby_cucco(platform::IMemory& mem, uptr actor, const std::array<f32, 3>& origin) noexcept {
  std::array<f32, 3> p{};
  if (!actor || !read_pod(mem, actor + kActorPos, p))
    return;
  const f32 dx = p[0] - origin[0], dy = p[1] - origin[1], dz = p[2] - origin[2];
  if (dx * dx + dy * dy + dz * dz > kCuccoWatchRadius * kCuccoWatchRadius)
    return;
  for (const auto& w : g_cucco_watches) {
    if (w.active && w.actor == actor)
      return;
  }
  for (auto& w : g_cucco_watches) {
    if (w.active)
      continue;
    const u32 astate = actor_state(mem, actor);
    const u32 verb = actor_cur_verb(mem, actor);
    u8 fr = 0;
    (void)bb_read_bool(mem, actor_own_blackboard(mem, actor), "DoForceReturnHome", fr);
    const f32 alpha = actor_model_alpha(mem, actor);
    w = CuccoWatch{.active = true,
                   .actor = actor,
                   .frames = 0,
                   .last_state = astate,
                   .last_verb = verb,
                   .last_force_ret = fr,
                   .logged_fade = alpha < 0.95f,
                   .last_pos = p};
    platform::log_printf("memfiles: watch cucco %#lx pos=%.1f,%.1f,%.1f state=%u verb=%#x alpha=%.2f force_ret=%u",
                         static_cast<unsigned long>(actor), static_cast<double>(p[0]),
                         static_cast<double>(p[1]), static_cast<double>(p[2]), astate, verb,
                         static_cast<double>(alpha), fr);
    return;
  }
}

void step_cucco_watches(platform::IMemory& mem) noexcept {
  for (auto& w : g_cucco_watches) {
    if (!w.active)
      continue;
    ++w.frames;
    if (w.frames > kCuccoWatchFrames || !actor_mapped(mem, w.actor)) {
      if (w.frames <= kCuccoWatchFrames)
        platform::log_printf("memfiles: cucco +%df %#lx unmapped", w.frames,
                             static_cast<unsigned long>(w.actor));
      w.active = false;
      continue;
    }
    const u32 ast = actor_state(mem, w.actor);
    const u32 verb = actor_cur_verb(mem, w.actor);
    u8 fr = 0;
    (void)bb_read_bool(mem, actor_own_blackboard(mem, w.actor), "DoForceReturnHome", fr);
    const f32 alpha = actor_model_alpha(mem, w.actor);
    std::array<f32, 3> p{};
    (void)read_pod(mem, w.actor + kActorPos, p);
    const f32 dx = p[0] - w.last_pos[0], dy = p[1] - w.last_pos[1], dz = p[2] - w.last_pos[2];
    const bool jumped = dx * dx + dy * dy + dz * dz > 25.0f;
    const bool fade_now = alpha < 0.95f && !w.logged_fade;
    if (ast != w.last_state || verb != w.last_verb || fr != w.last_force_ret || fade_now || jumped) {
      platform::log_printf("memfiles: cucco +%df %#lx state=%u->%u verb=%#x->%#x alpha=%.2f force_ret=%u pos=%.1f,%.1f,%.1f",
                           w.frames, static_cast<unsigned long>(w.actor), w.last_state, ast, w.last_verb,
                           verb, static_cast<double>(alpha), fr, static_cast<double>(p[0]),
                           static_cast<double>(p[1]), static_cast<double>(p[2]));
      w.last_state = ast;
      w.last_verb = verb;
      w.last_force_ret = fr;
      if (fade_now)
        w.logged_fade = true;
      w.last_pos = p;
    }
    if (ast >= game::kActorStateDead)
      w.active = false;
  }
}

}  // namespace gz::features::memfile_detail
