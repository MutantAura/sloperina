#include "features/saves/memfile/memfile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

#include "app/binds.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "core/hash.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/scene/eventskip.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/timeofday.hpp"
#include "features/scene/warp.hpp"
#include "game/offsets.hpp"
#include "game/actors.hpp"
#include "game/world.hpp"
#include "game/camera.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "game/pouch.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"
#include "render/cpu_ui.hpp"

#include "game/generated/memfilefields.h"

#ifndef PACKAGE_VERSION
#define PACKAGE_VERSION "dev"
#endif

namespace gz::features {

namespace {

// GameDataMgr file 0 descriptor offsets.
constexpr u32 kGdMgrFileCount = 0xCC0u;
constexpr u32 kGdMgrFilesPtr = 0xCC8u;
constexpr u32 kGdMgrActiveSaves = 0xD0Cu;
constexpr u32 kGdMgrSyncBusy = 0xD10u;
constexpr u32 kGdDescStride = 0x80u;
constexpr u32 kGdDescBufSize = 0x50u;
constexpr u32 kGdDescWritten = 0x58u;
constexpr u32 kGdDescSaveBuf = 0x60u;
constexpr u32 kGdDescFlags = 0x78u;
constexpr u32 kGdDescLoadOk = 0x7Au;
constexpr u8 kGdFlagSaveReq = 0x01u;
constexpr u8 kGdFlagLoadReq = 0x02u;
constexpr u8 kGdFlagSaveWork = 0x04u;

// GameData field hashes.
constexpr u32 kFieldStartPos = "CurrentStartPosName"_mmh3;
constexpr u32 kFieldReqResetGimmick = 0x3FC35576u;
constexpr u32 kFieldResetGimmickOpt = 0x37B1DAC9u;
constexpr u32 kFieldAlreadyResetLoad = 0x8CD71F3Au;
constexpr u32 kFieldSetChildManually = 0x86724737u;
constexpr u32 kFieldOverrideTraverse = 0x7325CE62u;
constexpr u32 kFieldOverrideTraversePos = "DebugParam.OverrideTraversePos"_mmh3;
constexpr u32 kFieldIsGameOver = 0x2FD0BC6Cu;
constexpr u32 kFieldBootEvent = 0xA242CCC2u;
constexpr u32 kFieldBootStarter = 0x3AD1FD51u;
constexpr u32 kFieldFwBanc = 0xB09FBD99u;
constexpr u32 kFieldFwPos = 0xBEB37B31u;

// Scene & component offsets (same on 1.0.0 and 1.1.1).
constexpr u32 kSceneSequence = 0;
constexpr u32 kSceneAutoSave = 12;
constexpr u32 kSceneMinigame = 18;
constexpr u32 kSceneTimer = 19;
constexpr u32 kSceneWarpMgr = 22;

constexpr u32 kAutoSaveSlotB = 0x178u;
constexpr u32 kAutoSaveSlotA = 0x198u;

constexpr u32 kPlayerRestart = 0x18A4u;
constexpr u32 kPlayerFallOrig = 0x18D4u;
constexpr u32 kPlayerFallPeak = 0x18E0u;
constexpr u32 kPlayerFallDist = 0x190Cu;
constexpr u32 kBaseFallOrig = 0x1898u;
constexpr u32 kBaseFallDist = 0x189Cu;

// Nayru's Love in the player component: frames left (on while above kNayruEps), its length, and a
// mark set to -1.0 whenever it's set or reset.
constexpr u32 kPlayerNayruLeft = 0x1634u;
constexpr u32 kPlayerNayruTotal = 0x1638u;
constexpr u32 kPlayerNayruMark = 0x163Cu;
constexpr f32 kNayruEps = 1.19e-7f;

constexpr u32 kProbePos = 0xE0u;
constexpr u32 kProbeCRecords = 0x950u;
constexpr u32 kProbeCRecBytes = 0x240u;
constexpr u32 kProbeCMaxLevel = 0xB90u;
constexpr u32 kProbeCOrigin = 0xB94u;
constexpr u32 kProbeCCell = 0xBACu;
constexpr u32 kProbeCFace = 0xBB8u;
constexpr u32 kProbeCExtraFlg = 0xBC0u;
constexpr u32 kProbeCExtraCnt = 0xD48u;
constexpr u32 kProbeCDist3 = 0x1158u;
constexpr u32 kProbeCDist2 = 0x115Cu;
constexpr u32 kProbeCPhase = 0x1160u;
constexpr usize kProbeMapSize = 0x1168u;
constexpr f32 kProbeDefaultDy = 0.585f;
constexpr u32 kFltMaxBits = 0x7F7FFFFFu;
constexpr u32 kPlayerGndFlags = 0x13D0u;
constexpr u32 kPlayerGndFar = 0x2000000u;

// Sequence/Main.module.ainb: its ResetGimmick branch ends on node 15 alone, which leaves the item
// wheel's frame counter (node 23's branch) dead until Main is left; pointed at 23 before a fast load.
constexpr usize kMainAinbSize = 11395u;
constexpr u32 kMainAinbResetTo = 0x1204u;
constexpr u32 kSeqHolders = 0xE8u;
constexpr u32 kSeqHoldersMax = 16u;
constexpr u32 kHolderController = 0x18u;
constexpr u32 kCtrlDefCount = 0x168u;
constexpr u32 kCtrlDefs = 0x170u;
constexpr u32 kCtrlDefsMax = 0x15Eu;
constexpr u32 kDefFile = 0x10u;
constexpr std::array<u8, 0x40> kMainAinbHead = {
    0x41, 0x49, 0x42, 0x20, 0x08, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x24, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xfc, 0x08, 0x00, 0x00, 0x60, 0x27, 0x00, 0x00, 0x5c, 0x27, 0x00, 0x00, 0x58, 0x22, 0x00, 0x00,
    0x6c, 0x26, 0x00, 0x00, 0x98, 0x24, 0x00, 0x00, 0x6c, 0x26, 0x00, 0x00, 0x58, 0x22, 0x00, 0x00,
};
// The transition plug's context after its index: 7 (its transition entry) and the next plug's 4.
constexpr std::array<u8, 8> kMainAinbResetPlugTail = {0x07, 0, 0, 0, 0x04, 0, 0, 0};

// Timeouts & frame thresholds.
constexpr u32 kSaveReqTimeout = 60u;
constexpr u32 kSaveWaitTimeout = 180u;
constexpr u32 kEventCancelTimeout = 5u * kGameFps;
constexpr u32 kGdLoadTimeout = 120u;
constexpr u32 kFastMoveTimeout = 15u;
constexpr u32 kFastMoveRetry = 3u;
constexpr u32 kResetTimeout = 180u;
constexpr u32 kLoadStartTimeout = 10u * kGameFps;
constexpr u32 kArrivalTimeout = 60u * kGameFps;
constexpr u32 kSettleTimeout = 2u * kGameFps;
constexpr u32 kQuietFrames = 3u;
constexpr u32 kMoveTimeout = kGameFps;
constexpr u32 kMoveRetryEvery = 4u;
constexpr u32 kActorRestorePasses = 4u;
constexpr u32 kCameraWait = 5u * kGameFps;
constexpr u32 kCameraWriteFrames = 10u;
constexpr u32 kCameraSettleMax = kGameFps;
constexpr u32 kCameraGuardFrames = 4u * kGameFps;
constexpr u32 kCameraGuardReapplies = 3u;
constexpr f32 kCameraNear = 0.1f;
constexpr f32 kCameraStill = 0.01f;

constinit MemfileStore g_memfile_store{};

// 4 MiB pool kept outside MemfileFeature so its zero-initialized backing stays in .bss.
constinit MemfilePool g_memfile_pool{};

constexpr usize kSessionScalarsMax = 1024;
constexpr usize kSessionStrsMax = 128;

uptr gd_file0_desc(const game::GameEnv& env, uptr& mgr_out, u32& buf_size_out) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return 0;
  const uptr mgr = gd->manager();
  if (!mgr)
    return 0;
  auto& mem = *env.mem;
  auto count = mem.read<u32>(mgr + kGdMgrFileCount);
  const uptr files =
      mapped_ptr(mem, mgr + kGdMgrFilesPtr, kGdDescStride, platform::MemPerm::ReadWrite);
  if (!count || *count == 0 || !files)
    return 0;
  auto buf_size = mem.read<u32>(files + kGdDescBufSize);
  if (!buf_size || *buf_size < 64u || *buf_size > kGdMaxSaveBuf)
    return 0;
  mgr_out = mgr;
  buf_size_out = *buf_size;
  return files;
}

void world_hook(const game::GameEnv& env, u32 fn_off) noexcept {
  if (const uptr wm = game::world_manager())
    (void)env.call<void(uptr)>(fn_off, wm);
}

void navi_on_load(const game::GameEnv& env) noexcept {
  if (!env.build->navi_scene_ptr || !env.build->navi_get || !env.build->navi_on_load)
    return;
  const auto scene = env.singleton(env.build->navi_scene_ptr);
  if (!scene)
    return;
  const uptr navi = game::call_game<uptr(uptr)>(env.main_base, env.build->navi_get, scene->addr());
  if (navi >= 0x1000u)
    game::call_game<void(uptr)>(env.main_base, env.build->navi_on_load, navi);
}

uptr find_scene_component(const game::GameEnv& env, u32 index) noexcept {
  const auto comps = game::scene_components(env);
  return comps ? comps->at(env, index) : 0;
}

// The scene's AutoSaveMgr, when its save-position slots are mapped writable; else 0.
uptr autosave_mgr(const game::GameEnv& env) noexcept {
  const uptr m = find_scene_component(env, kSceneAutoSave);
  return env.has_vtable(m, env.build->vt_autosave) &&
                 env.mem->is_mapped(m, kAutoSaveSlotA + kSavePosSlotBytes,
                                    platform::MemPerm::ReadWrite)
             ? m
             : 0;
}

// Calls slot 6 of `m`'s vtable (the "apply everything" method) when it is a function of the game.
void call_vt_apply_all(const game::GameEnv& env, uptr m) noexcept {
  static constexpr std::array<u8, 0x20> kEverything{};
  if (auto* apply = env.virtual_fn<void(uptr, const void*)>(m, 6u * 8u))
    apply(m, kEverything.data());
}

void resync_scene_gd_component(const game::GameEnv& env, u32 index, u32 vt_off) noexcept {
  if (!vt_off)
    return;
  const uptr m = find_scene_component(env, index);
  if (!m)
    return;
  const uptr vt = env.main_base + vt_off;
  if (env.mem->read_ptr(m).value_or(0) != vt)
    return;
  call_vt_apply_all(env, m);
}

// Everything that caches GameData and re-reads it only on a real save load.
void resync_after_gd_load(const game::GameEnv& env) noexcept {
  world_hook(env, env.build->wm_on_load);
  navi_on_load(env);
  if (!quests_feature().sync_on_load())
    platform::log_printf("memfiles: quest manager not resynced (not known or not ready)");
  resync_scene_gd_component(env, kSceneTimer, env.build->vt_timer_mgr);
  resync_scene_gd_component(env, kSceneMinigame, env.build->vt_minigame_mgr);
}

// WarpMgr places Farore's Wind's sparkle only when told GameData changed, and ResetGimmick keeps it.
void refresh_warp_mgr(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  const uptr m = find_scene_component(env, kSceneWarpMgr);
  if (!m || !env.mem->is_mapped(m, 0xD0u, platform::MemPerm::ReadWrite) ||
      env.mem->read_ptr(m).value_or(0) != env.main_base + env.build->vt_warp_mgr) {
    platform::log_printf("memfiles: WarpMgr not found: Farore's Wind sparkle not refreshed");
    return;
  }
  call_vt_apply_all(env, m);
  auto gd = game::active_gamedata();
  if (!gd)
    return;
  const auto fw_map = gd->get_str(kFieldFwBanc);
  if (fw_map && !fw_map->empty() && !st.map.empty() && *fw_map == st.map.view()) {
    if (auto pos = gd->get_vec3(kFieldFwPos); pos.has_value())
      game::call_game<void(uptr, f32, f32, f32)>(env.main_base, env.build->warp_mgr_place, m, pos->x,
                                                 pos->y, pos->z);
  }
}

// Points Main.module's ResetGimmick transition at the root, if the file is at `f`; true when it is
// Main.module.
bool patch_main_ainb(platform::IMemory& mem, uptr f) noexcept {
  if (!f || !mem.is_mapped(f, kMainAinbSize, platform::MemPerm::ReadWrite))
    return false;
  std::array<u8, 0x40> head{};
  if (!mem.read_bytes(f, head) || head != kMainAinbHead)
    return false;
  std::array<u8, 12> plug{};
  if (!mem.read_bytes(f + kMainAinbResetTo, plug))
    return false;
  if (std::memcmp(plug.data() + 4, kMainAinbResetPlugTail.data(), 8) != 0 ||
      (plug[0] != 15 && plug[0] != 23) || plug[1] || plug[2] || plug[3])
    return false;
  if (plug[0] != 23) {
    (void)mem.write<u8>(f + kMainAinbResetTo, 23u);
    platform::log_printf("memfiles: Main.module at %lx: ResetGimmick now returns to the root",
                         static_cast<unsigned long>(f));
  }
  return true;
}

// Before a fast load: patches the loaded Main.module, found through the Sequence component's
// AI controllers and the AINB files they loaded.
void patch_main_module(const game::GameEnv& env) noexcept {
  auto& mem = *env.mem;
  const uptr sequence = find_scene_component(env, kSceneSequence);
  const uptr holders = sequence ? aptr(mem, sequence + kSeqHolders) : 0;
  const u32 n_holders = holders ? mem.read<u32>(holders).value_or(0) : 0;
  const uptr holder_list = (n_holders && n_holders <= kSeqHoldersMax) ? aptr(mem, holders + 8u) : 0;
  for (u32 i = 0; holder_list && i < n_holders; ++i) {
    const uptr holder = aptr(mem, holder_list + i * 8u);
    const uptr ctrl = holder ? aptr(mem, holder + kHolderController) : 0;
    const u32 n_defs = ctrl ? mem.read<u32>(ctrl + kCtrlDefCount).value_or(0) : 0;
    if (!ctrl || n_defs > kCtrlDefsMax)
      continue;
    const uptr defs = aptr(mem, ctrl + kCtrlDefs);
    for (u32 k = 0; defs && k < n_defs; ++k) {
      const uptr def = aptr(mem, defs + k * 8u);
      if (def && patch_main_ainb(mem, mem.read_ptr(def + kDefFile).value_or(0)))
        return;
    }
  }
  platform::log_printf("memfiles: Main.module not found: no item wheel after this fast load");
}

void reset_preactor_flags(const game::GameEnv& env) noexcept {
  u8 yes = 1;
  std::array<u64, 10> node{};
  for (usize i = 4; i <= 8; ++i)
    node[i] = reinterpret_cast<u64>(&yes);
  game::call_game<void(void*)>(env.main_base, env.build->preactor_update_flags, node.data());
}

bool player_and_base_components(const game::GameEnv& env, uptr& player_out,
                                uptr& base_out) noexcept {
  const uptr link = game::link_actor();
  if (!link)
    return false;
  auto& mem = *env.mem;
  const uptr player = game::actor_component(mem, link, game::off::kCompPlayer);
  const uptr base = game::actor_component(mem, link, game::off::kCompBase);
  if (!player || !base || !mem.is_mapped(player, 0x1914u, platform::MemPerm::ReadWrite) ||
      !mem.is_mapped(base, 0x18A4u, platform::MemPerm::ReadWrite) || mem.read_ptr(player + 0x18u).value_or(0) != link ||
      mem.read_ptr(base + 0x1340u).value_or(0) != link) {
    return false;
  }
  player_out = player;
  base_out = base;
  return true;
}

uptr probe_component(const game::GameEnv& env) noexcept {
  const uptr link = game::link_actor();
  if (!link)
    return 0;
  auto& mem = *env.mem;
  const uptr probe = game::actor_component(mem, link, game::off::kCompProbe);
  return (probe && mem.is_mapped(probe, kProbeMapSize, platform::MemPerm::ReadWrite)) ? probe : 0;
}

// sead::GlobalRandom's xorshift128 state: [[main + global_random_ptr]].
uptr global_random_ptr(const game::GameEnv& env) noexcept {
  auto& mem = *env.mem;
  const uptr holder = mem.read_ptr(env.main_base + env.build->global_random_ptr).value_or(0);
  const uptr rng = holder ? mem.read_ptr(holder).value_or(0) : 0;
  return (rng && (rng & 3u) == 0 && mem.is_mapped(rng, 16u, platform::MemPerm::ReadWrite)) ? rng : 0;
}

uptr nayru_player_component(const game::GameEnv& env) noexcept {
  const uptr link = game::link_actor();
  const uptr c = link ? game::actor_component(*env.mem, link, game::off::kCompPlayer) : 0;
  return (c && env.mem->is_mapped(c + kPlayerNayruLeft, 12, platform::MemPerm::ReadWrite)) ? c : 0;
}

void capture_session_fields(MemfileSlot& st, MemfilePool& pool) noexcept {
  st.s_scalars.reset();
  st.s_scalar_count = 0;
  st.s_strs.reset();
  st.s_str_count = 0;

  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  auto scratch = game_scratch();
  const auto scalars = scratch.array<SessionScalar>(kSessionScalarsMax);
  const auto strs = scratch.array<SessionStr>(kSessionStrsMax);
  u32 n = 0, n_str = 0;
  for (const auto& f : game::data::memfile_fields()) {
    if (n >= scalars.size())
      break;
    const u32 hash = f.hash;
    SessionScalar sc{};
    sc.hash = hash;
    const auto put = [&](SessionKind kind, const auto& v) noexcept {
      sc.kind = static_cast<u8>(kind);
      sc.width = sizeof(v);
      std::memcpy(sc.val.data(), &v, sizeof(v));
      scalars[n++] = sc;
    };
    if (auto b = gd->get_bool(hash); b.has_value()) {
      put(SessionKind::Bool, static_cast<u8>(*b ? 1u : 0u));
    } else if (auto v = gd->get_int(hash); v.has_value()) {
      put(SessionKind::Int, *v);
    } else if (auto fl = gd->get_float(hash); fl.has_value()) {
      put(SessionKind::Float, *fl);
    } else if (auto e = gd->get_enum(hash); e.has_value()) {
      put(SessionKind::Enum, *e);
    } else if (auto v3 = gd->get_vec3(hash); v3.has_value()) {
      const std::array<f32, 3> v{v3->x, v3->y, v3->z};
      put(SessionKind::Vec3, v);
    } else if (auto str = gd->get_str(hash); str.has_value() && n_str < strs.size()) {
      SessionStr& e = strs[n_str++];
      e = SessionStr{};
      e.hash = hash;
      const usize len = str->size() < kGdStrLen - 1 ? str->size() : kGdStrLen - 1;
      std::memcpy(e.val.data(), str->c_str(), len);
    }
  }
  if (n > 0) {
    st.s_scalars = MemfileBuf::alloc_array<SessionScalar>(pool, n);
    if (st.s_scalars) {
      std::memcpy(st.s_scalars.data(), scalars.data(), n * sizeof(SessionScalar));
      st.s_scalar_count = n;
    }
  }
  if (n_str > 0) {
    st.s_strs = MemfileBuf::alloc_array<SessionStr>(pool, n_str);
    if (st.s_strs) {
      std::memcpy(st.s_strs.data(), strs.data(), n_str * sizeof(SessionStr));
      st.s_str_count = n_str;
    }
  }
}

template <typename T>
T scalar_val(const SessionScalar& sc) noexcept {
  T v{};
  std::memcpy(&v, sc.val.data(), sizeof(T));
  return v;
}

void restore_session_fields(const MemfileSlot& st) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;
  u32 total = 0;
  if (st.s_scalars && st.s_scalar_count > 0) {
    const auto* arr = st.s_scalars.as<SessionScalar>();
    for (u32 i = 0; i < st.s_scalar_count; ++i) {
      const auto& sc = arr[i];
      bool ok = false;
      switch (static_cast<SessionKind>(sc.kind)) {
        case SessionKind::Bool:
          ok = gd->set_bool(sc.hash, sc.val[0] != 0);
          break;
        case SessionKind::Int:
          gd->set_int(sc.hash, scalar_val<i32>(sc));
          ok = true;
          break;
        case SessionKind::Float:
          ok = gd->set_float(sc.hash, scalar_val<f32>(sc));
          break;
        case SessionKind::Enum:
          ok = gd->set_enum(sc.hash, scalar_val<u32>(sc));
          break;
        case SessionKind::Vec3: {
          const auto v = scalar_val<std::array<f32, 3>>(sc);
          ok = gd->set_vec3(sc.hash, Vec3{v[0], v[1], v[2]});
          break;
        }
        default:
          break;
      }
      total += ok ? 1u : 0u;
    }
  }
  if (st.s_strs && st.s_str_count > 0) {
    const auto* arr = st.s_strs.as<SessionStr>();
    for (u32 i = 0; i < st.s_str_count; ++i) {
      usize len = 0;
      while (len < kGdStrLen && arr[i].val[len])
        ++len;
      total += gd->set_str(arr[i].hash, std::string_view(arr[i].val.data(), len)) ? 1u : 0u;
    }
  }
  platform::log_printf("memfiles: %u session fields restored", total);
}

bool near_saved_pos(const MemfileSlot& st) noexcept {
  const auto p = game::link_drawn_pos();
  if (!st.have_pos || !p)
    return false;
  const f64 dx = p->x - st.x, dy = p->y - st.y, dz = p->z - st.z;
  return dx * dx + dy * dy + dz * dz <= 4.0;
}

void clear_far_flag(const game::GameEnv& env) noexcept {
  uptr player = 0, base = 0;
  if (player_and_base_components(env, player, base)) {
    const u32 gf = env.mem->read<u32>(player + kPlayerGndFlags).value_or(0);
    (void)env.mem->write<u32>(player + kPlayerGndFlags, gf & ~kPlayerGndFar);
  }
}

// Clears Probe C's held 8-unit anchor so its next tick casts all its rays afresh.
void clear_void_ring(const game::GameEnv& env) noexcept {
  auto& mem = *env.mem;
  if (const uptr probe = probe_component(env)) {
    static constexpr std::array<u8, kProbeCRecBytes> kZeros{};
    (void)mem.write_bytes(probe + kProbeCRecords, kZeros);
    (void)mem.write<i32>(probe + kProbeCMaxLevel, -1);
    (void)mem.write<u8>(probe + game::off::kProbeCHit, 0u);
    (void)mem.write<u32>(probe + kProbeCExtraFlg, 0u);
    (void)mem.write<i32>(probe + kProbeCExtraCnt, -1);
    (void)mem.write<u32>(probe + kProbeCDist3, kFltMaxBits);
    (void)mem.write<u32>(probe + kProbeCDist2, kFltMaxBits);
    (void)mem.write<u32>(probe + kProbeCPhase, 0u);
  }
  clear_far_flag(env);
}

// Restores Probe C's saved 8-unit fence state (pointer-free fields only); without one, clears it.
void restore_void_ring(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  if (!st.have_void_ring) {
    clear_void_ring(env);
    return;
  }
  auto& mem = *env.mem;
  const uptr probe = probe_component(env);
  if (!probe)
    return;
  static constexpr std::array<u8, kProbeCRecBytes> kZeros{};
  (void)mem.write_bytes(probe + kProbeCRecords, kZeros);
  (void)mem.write<i32>(probe + kProbeCMaxLevel, -1);
  (void)mem.write<u32>(probe + kProbeCExtraFlg, 0u);
  (void)mem.write<i32>(probe + kProbeCExtraCnt, -1);
  if (st.void_ring_hit && finite_coords(st.void_ring_point)) {
    (void)write_pod(mem, probe + kProbeCOrigin, st.void_ring_origin);
    (void)write_pod(mem, probe + game::off::kProbeCPoint, st.void_ring_point);
    (void)write_pod(mem, probe + kProbeCCell, st.void_ring_cell);
    (void)mem.write<i32>(probe + kProbeCFace, st.void_ring_face);
    (void)mem.write<u8>(probe + game::off::kProbeCHit, 1u);
    (void)mem.write<u32>(probe + kProbeCPhase, st.void_ring_phase % 10u);
    std::array<f32, 3> q{};
    if (!st.have_pos || near_saved_pos(st)) {
      (void)read_pod(mem, probe + kProbePos, q);
    } else {
      q = {static_cast<f32>(st.x), static_cast<f32>(st.y) + kProbeDefaultDy, static_cast<f32>(st.z)};
    }
    const f32 dx = q[0] - st.void_ring_point[0];
    const f32 dy = q[1] - st.void_ring_point[1];
    const f32 dz = q[2] - st.void_ring_point[2];
    const f32 d2_sq = dx * dx + dz * dz;
    (void)mem.write<f32>(probe + kProbeCDist3, fast_sqrtf(d2_sq + dy * dy));
    (void)mem.write<f32>(probe + kProbeCDist2, fast_sqrtf(d2_sq));
  } else {
    (void)mem.write<u8>(probe + game::off::kProbeCHit, 0u);
    (void)mem.write<u32>(probe + kProbeCDist3, kFltMaxBits);
    (void)mem.write<u32>(probe + kProbeCDist2, kFltMaxBits);
    (void)mem.write<u32>(probe + kProbeCPhase, 0u);
  }
  clear_far_flag(env);
}

void sync_void_ring_during_load(const game::GameEnv& env, const MemfileSlot& st,
                                bool on_move_start) noexcept {
  if (st.have_void_ring && near_saved_pos(st))
    restore_void_ring(env, st);
  else if (on_move_start)
    clear_void_ring(env);
}

void capture_link_extra(const game::GameEnv& env, MemfileSlot& st) noexcept {
  auto& mem = *env.mem;
  const uptr link = game::link_actor();
  if (link) {
    if (auto v = game::cct_velocity(link); v.has_value()) {
      st.vel = *v;
      st.have_vel = true;
    }
  }

  uptr player = 0, base = 0;
  if (player_and_base_components(env, player, base)) {
    const std::array<uptr, 6> fall_addrs = {player + kPlayerFallOrig, player + kPlayerFallPeak,
                                            player + game::off::kPlayerJsHeight, player + kPlayerFallDist,
                                            base + kBaseFallOrig,     base + kBaseFallDist};
    for (usize i = 0; i < fall_addrs.size(); ++i)
      st.fall[i] = mem.read<f32>(fall_addrs[i]).value_or(0.0f);
    st.have_fall = true;
    if (mem.read_bytes(player + kPlayerRestart, st.player_restart))
      st.have_restart = true;
  }

  if (const uptr c = nayru_player_component(env)) {
    st.nayru_left = mem.read<f32>(c + kPlayerNayruLeft).value_or(0.0f);
    st.nayru_total = mem.read<f32>(c + kPlayerNayruTotal).value_or(0.0f);
    if (!(st.nayru_left > kNayruEps))
      st.nayru_left = st.nayru_total = 0.0f;
    st.have_nayru = true;
  }

  if (const uptr autosave = autosave_mgr(env)) {
    if (mem.read_bytes(autosave + kAutoSaveSlotA, st.savepos_a) &&
        mem.read_bytes(autosave + kAutoSaveSlotB, st.savepos_b)) {
      st.have_savepos = true;
    }
  }

  if (uptr rng = global_random_ptr(env)) {
    if (read_pod(mem, rng, st.rng) && (st.rng[0] | st.rng[1] | st.rng[2] | st.rng[3]) != 0)
      st.have_rng = true;
  }

  if (uptr probe = probe_component(env)) {
    st.void_ring_hit = mem.read<u8>(probe + game::off::kProbeCHit).value_or(0) & 1u;
    (void)read_pod(mem, probe + game::off::kProbeCPoint, st.void_ring_point);
    (void)read_pod(mem, probe + kProbeCOrigin, st.void_ring_origin);
    (void)read_pod(mem, probe + kProbeCCell, st.void_ring_cell);
    st.void_ring_face = mem.read<i32>(probe + kProbeCFace).value_or(0);
    st.void_ring_phase = mem.read<u32>(probe + kProbeCPhase).value_or(0) % 10u;
    st.have_void_ring =
        !st.void_ring_hit || (finite_coords(st.void_ring_point) && finite_coords(st.void_ring_origin));
  }
}

void restore_link_extra(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  auto& mem = *env.mem;
  const uptr link = game::link_actor();
  uptr player = 0, base = 0;
  const bool have_pb = player_and_base_components(env, player, base);

  if (st.have_fall && have_pb) {
    const std::array<uptr, 6> fall_addrs = {player + kPlayerFallOrig, player + kPlayerFallPeak,
                                            player + game::off::kPlayerJsHeight, player + kPlayerFallDist,
                                            base + kBaseFallOrig,     base + kBaseFallDist};
    for (usize i = 0; i < fall_addrs.size(); ++i)
      (void)mem.write<f32>(fall_addrs[i], st.fall[i]);
  } else if (link) {
    (void)game::cct_clear_fall_distance(link);
  }

  if (st.have_restart && have_pb)
    (void)mem.write_bytes(player + kPlayerRestart, st.player_restart);

  if (st.have_savepos) {
    if (const uptr autosave = autosave_mgr(env)) {
      (void)mem.write_bytes(autosave + kAutoSaveSlotA, st.savepos_a);
      (void)mem.write_bytes(autosave + kAutoSaveSlotB, st.savepos_b);
    }
  }

  if (st.have_rng && (st.rng[0] | st.rng[1] | st.rng[2] | st.rng[3]) != 0) {
    if (uptr rng = global_random_ptr(env))
      (void)write_pod(mem, rng, st.rng);
  }

  restore_void_ring(env, st);

  if (st.have_vel && link)
    (void)game::cct_set_velocity(link, st.vel);
}

// Nayru's Love lives in the player component, which a fast load never rebuilds: its time is put
// back (or the barrier ended) here.
void restore_nayru(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  const uptr c = st.have_nayru ? nayru_player_component(env) : 0;
  if (!c)
    return;
  auto& mem = *env.mem;
  const bool on = mem.read<f32>(c + kPlayerNayruLeft).value_or(0.0f) > kNayruEps;
  if (st.nayru_left > kNayruEps) {
    (void)mem.write<f32>(c + kPlayerNayruLeft, st.nayru_left);
    (void)mem.write<f32>(c + kPlayerNayruTotal, st.nayru_total);
    (void)mem.write<f32>(c + kPlayerNayruMark, -1.0f);
  } else if (on) {
    game::call_game<void(uptr)>(env.main_base, env.build->player_nayru_reset, c);
  }
}

void restore_vitals_and_gear(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  if (st.have_time)
    (void)timeofday_feature().set_seconds(static_cast<f32>(st.time_sec));
  if (st.have_life) {
    if (auto hp = game::link_health(); hp.has_value()) {
      const i32 mx = hp->max.read().value_or(st.life);
      (void)hp->cur.write(st.life <= mx ? st.life : mx);
    }
  }
  if (st.have_magic) {
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      (void)gd->poke_int(game::field::kMagic.hash, st.magic);
      gd->set_int(game::field::kMagic.hash, st.magic);
    }
  }
  (void)game::gear_reapply_now();
  if (env.valid())
    restore_nayru(env, st);
}

// Link at his saved position (within 0.25) at least 2 frames after the move, facing the saved way
// (position only from 12 frames, in case a slope or wall holds his yaw).
bool link_at(const MemfileSlot& st, u32 frames) noexcept {
  if (frames < 2)
    return false;
  const auto p = game::link_drawn_pos();
  if (!p)
    return false;
  if (std::fabs(p->x - st.x) >= 0.25 || std::fabs(p->y - st.y) >= 0.25 ||
      std::fabs(p->z - st.z) >= 0.25)
    return false;
  if (st.fx * st.fx + st.fz * st.fz >= 0.25 && frames < 12) {
    const auto f = game::link_facing();
    if (!f || f->fx * st.fx + f->fz * st.fz < 0.98)
      return false;
  }
  return true;
}

// Teleports Link's controller to the saved position, turned to the saved facing.
bool move_link(const MemfileSlot& st) noexcept {
  const auto cct = game::link_cct();
  if (!cct)
    return false;
  if (!game::cct_set_position(*cct, Vec3{static_cast<f32>(st.x), static_cast<f32>(st.y),
                                         static_cast<f32>(st.z)}))
    return false;
  if (st.fx * st.fx + st.fz * st.fz >= 0.25) {
    const f32 c = static_cast<f32>(st.fz), sn = static_cast<f32>(st.fx);
    (void)game::cct_set_rotation(*cct, {c, 0.0f, sn, 0.0f, 1.0f, 0.0f, -sn, 0.0f, c});
  }
  (void)game::cct_reset_vertical_velocity(cct->actor);
  return true;
}

void arm_load_overrides(const MemfileSlot& st) noexcept {
  auto gd = game::active_gamedata();
  if (!gd)
    return;
  (void)gd->set_bool(kFieldAlreadyResetLoad, true);
  (void)gd->set_bool(kFieldSetChildManually, true);
  if (st.have_pos) {
    (void)gd->set_vec3(kFieldOverrideTraversePos,
                       Vec3{static_cast<f32>(st.x), static_cast<f32>(st.y), static_cast<f32>(st.z)});
    (void)gd->set_bool(kFieldOverrideTraverse, true);
  } else {
    (void)gd->set_bool(kFieldOverrideTraverse, false);
  }
}

void clear_overrides() noexcept {
  auto gd = game::active_gamedata();
  if (!gd)
    return;
  (void)gd->set_bool(kFieldOverrideTraverse, false);
  (void)gd->set_bool(kFieldSetChildManually, false);
  (void)gd->set_bool(kFieldAlreadyResetLoad, false);
  (void)gd->set_bool(kFieldReqResetGimmick, false);
}

void clear_boot_event() noexcept {
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    (void)gd->set_str(kFieldBootEvent, "");
    (void)gd->set_str(kFieldBootStarter, "");
  }
}

bool gd_loading_banc() noexcept {
  auto gd = game::active_gamedata();
  return gd && gd->get_bool(game::field::kIsLoadingBanc.hash).value_or(false);
}

bool in_cutscene() noexcept { return !eventskip_feature().flow_name().empty(); }

// The game's pause screen or map is up (the item wheel, which pauses with no menu screen, isn't).
bool pause_menu_up() noexcept {
  auto gd = game::active_gamedata();
  return gd && gd->game_paused() && gd->game_menu_screen();
}

// A GameData load request finished: 1 accepted, -1 rejected or unreadable, 0 still running.
int gd_load_result(const game::GameEnv& env) noexcept {
  uptr mgr = 0;
  u32 buf_size = 0;
  const uptr desc0 = env.valid() ? gd_file0_desc(env, mgr, buf_size) : 0;
  if (!desc0)
    return -1;
  if (env.mem->read<u8>(desc0 + kGdDescFlags).value_or(0) & kGdFlagLoadReq)
    return 0;
  return env.mem->read<u8>(desc0 + kGdDescLoadOk).value_or(0) ? 1 : -1;
}

bool request_gd_load(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  uptr mgr = 0;
  u32 buf_size = 0;
  return env.valid() && st.save_buf && gd_file0_desc(env, mgr, buf_size) &&
         buf_size >= st.save_buf.size() &&
         game::call_game<bool(void*, const void*, int)>(env.main_base, env.build->gd_request_load,
                                                        reinterpret_cast<void*>(mgr),
                                                        st.save_buf.data(), 0);
}

std::string_view active_game_version() noexcept {
  const auto env = game::active_env();
  return (env.valid() && env.build) ? env.build->version : std::string_view{"1.0.0"};
}

}  // namespace

constinit MemfileFeature g_memfile{};
MemfileStore& MemfileFeature::store() noexcept { return g_memfile_store; }

MemfilePool& MemfileFeature::pool() noexcept { return g_memfile_pool; }

bool MemfileFeature::loading() const noexcept {
  return !std::holds_alternative<Idle>(state_) && !std::holds_alternative<SavingGd>(state_) &&
         !std::holds_alternative<CameraGuard>(state_);
}

void MemfileFeature::set_status(std::string_view msg) noexcept {
  status_.assign(msg);
  if (!msg.empty())
    platform::log_printf("memfiles: %.*s", static_cast<int>(msg.size()), msg.data());
}

void MemfileFeature::clear_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return;
  end_camera_guard();
  if (busy()) {
    render::post_notice("memfile is busy");
    return;
  }
  store().slots[idx].clear();
}

void MemfileFeature::format_slot_text(usize idx, StringSink& out) const noexcept {
  if (idx >= kMemfileSlots)
    return;
  out.cat(static_cast<i64>(idx + 1), ": ");
  const auto& s = store().slots[idx];
  if (!s.occupied) {
    out.cat("empty");
    return;
  }
  out.cat(s.map.view());
  if (s.is_child.has_value())
    out.cat(*s.is_child ? " (child)" : " (adult)");
}

// The load is over but its camera is still watched: a new save or load ends that.
void MemfileFeature::end_camera_guard() noexcept {
  if (std::holds_alternative<CameraGuard>(state_))
    state_ = Idle{};
}

void MemfileFeature::save_fail(std::string_view msg) noexcept {
  platform::log_printf("memfile save: %.*s", static_cast<int>(msg.size()), msg.data());
  render::post_notice(msg);
  // The save worker may still hold the buffer: keep it until it's done.
  const auto env = game::active_env();
  uptr mgr = 0;
  u32 buf_size = 0;
  const uptr desc0 = env.valid() ? gd_file0_desc(env, mgr, buf_size) : 0;
  if (saving_staging_ && desc0 &&
      (env.mem->read<u8>(desc0 + kGdDescFlags).value_or(0) & kGdFlagSaveWork) &&
      env.mem->read_ptr(desc0 + kGdDescSaveBuf).value_or(0) ==
          reinterpret_cast<uptr>(saving_staging_.data())) {
    inflight_save_ = std::move(saving_staging_);
  }
  saving_staging_.reset();
  store().staging.clear();
  status_.clear();
  state_ = Idle{};
}

bool MemfileFeature::save_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  end_camera_guard();
  if (!std::holds_alternative<Idle>(state_) || inflight_save_) {
    render::post_notice("memfile is busy");
    return false;
  }
  const auto env = game::active_env();
  auto gd = game::active_gamedata();
  if (!env.valid() || !gd.has_value()) {
    render::post_notice("can't save a memfile: game data not found");
    return false;
  }
  if (gd_loading_banc() || warp_feature().pending()) {
    render::post_notice("can't save a memfile while a map is loading");
    return false;
  }
  const bool game_over = gd->get_bool(kFieldIsGameOver).value_or(false);
  if (in_cutscene() || game_over) {
    render::post_notice(game_over ? "can't save a memfile during a game over"
                                  : "can't save a memfile during a cutscene");
    return false;
  }
  if (pause_menu_up()) {
    render::post_notice("can't save a memfile while the game is paused");
    return false;
  }
  uptr mgr = 0;
  u32 buf_size = 0;
  if (!gd_file0_desc(env, mgr, buf_size)) {
    render::post_notice("can't save a memfile: game data not found");
    return false;
  }
  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value() || map->empty()) {
    render::post_notice("can't save a memfile: the map isn't known");
    return false;
  }

  clear_post_load_jobs();
  store().staging.clear();
  auto& s = store().staging;
  s.occupied = true;
  s.map = *map;
  if (auto start = gd->get_str(kFieldStartPos); start.has_value())
    s.start = *start;

  if (auto p = game::link_drawn_pos(); p.has_value()) {
    s.x = p->x;
    s.y = p->y;
    s.z = p->z;
    s.have_pos = true;
    if (auto f = game::link_facing(); f.has_value()) {
      s.fx = f->fx;
      s.fz = f->fz;
    }
  }
  if (auto hp = game::link_health(); hp.has_value()) {
    if (auto cur = hp->cur.read(); cur.has_value()) {
      s.life = *cur;
      s.have_life = true;
    }
  }
  if (auto mp = gd->get_int(game::field::kMagic.hash); mp.has_value()) {
    s.magic = *mp;
    s.have_magic = true;
  }
  if (auto t = timeofday_feature().get_seconds(); t.has_value()) {
    s.time_sec = static_cast<u32>(*t);
    s.have_time = true;
  }
  if (auto child = gd->get_bool(game::field::kIsChildhood); child.has_value())
    s.is_child = *child;

  if (session_)
    capture_session_fields(s, g_memfile_pool);
  capture_link_extra(env, s);
  capture_camera_state(env, s);
  if (actors_ && (!capture_actors_and_cuccos(s, g_memfile_pool) ||
                  !capture_held_actor(s, g_memfile_pool))) {
    store().staging.clear();
    render::post_notice("can't save a memfile: out of memory");
    return false;
  }

  auto staging = MemfileBuf::alloc(g_memfile_pool, buf_size);
  if (!staging) {
    store().staging.clear();
    render::post_notice("can't save a memfile: out of memory");
    return false;
  }
  saving_staging_ = std::move(staging);
  world_hook(env, env.build->wm_on_save);
  SavingGd sg{};
  sg.slot_idx = idx;
  sg.requested = game::call_game<bool(void*, void*, int)>(
      env.main_base, env.build->gd_request_save, reinterpret_cast<void*>(mgr),
      saving_staging_.data(), 0);
  state_ = sg;
  set_status("saving...");
  return true;
}

// Waiting for the game to take the save request, then to finish writing it into the buffer.
void MemfileFeature::frame(SavingGd& sg, const game::GameEnv& env) noexcept {
  ++sg.frames;
  uptr mgr = 0;
  u32 buf_size = 0;
  const uptr desc0 = env.valid() ? gd_file0_desc(env, mgr, buf_size) : 0;
  if (!sg.requested) {
    if (desc0)
      sg.requested = game::call_game<bool(void*, void*, int)>(
          env.main_base, env.build->gd_request_save, reinterpret_cast<void*>(mgr),
          saving_staging_.data(), 0);
    if (!sg.requested && sg.frames > kSaveReqTimeout)
      save_fail(desc0 ? "can't save a memfile: autosave busy"
                      : "can't save a memfile: game data not readable");
    if (sg.requested)
      sg.frames = 0;
    return;
  }
  if (!desc0) {
    if (sg.frames > kSaveWaitTimeout)
      save_fail("can't save a memfile: game data not readable");
    return;
  }
  auto& mem = *env.mem;
  const u8 flags = mem.read<u8>(desc0 + kGdDescFlags).value_or(0xFF);
  const u8 busy = mem.read<u8>(mgr + kGdMgrSyncBusy).value_or(1);
  const i32 active = mem.read<i32>(mgr + kGdMgrActiveSaves).value_or(1);
  if ((flags & (kGdFlagSaveReq | kGdFlagSaveWork)) == 0 && active <= 0 && busy == 0) {
    const u32 written = mem.read<u32>(desc0 + kGdDescWritten).value_or(0);
    u32 magic = 0;
    std::memcpy(&magic, saving_staging_.data(), sizeof(magic));
    if (magic != kGdSaveMagic || written < 16u || written > saving_staging_.size()) {
      save_fail("can't save a memfile: game data not readable");
      return;
    }
    const usize idx = sg.slot_idx;
    saving_staging_.shrink(written);
    store().staging.save_buf = std::move(saving_staging_);
    store().slots[idx] = std::move(store().staging);
    store().staging.clear();
    const auto& s = store().slots[idx];
    platform::log_printf("memfile %u saved: %s, %u bytes, %u scalars + %u strings, %u actors%s, %u cuccos%s%s",
                         static_cast<unsigned>(idx + 1), s.map.c_str(),
                         static_cast<unsigned>(s.save_buf.size()), s.s_scalar_count, s.s_str_count,
                         s.actor_count, s.actors_truncated ? " (capped)" : "", s.cucco_count,
                         s.held.valid ? ", holding " : "", s.held.valid ? s.held.pack_name.data() : "");
    set_status("saved");
    render::post_noticef("memfile %u saved", static_cast<unsigned>(idx + 1));
    state_ = Idle{};
    return;
  }
  if (sg.frames > kSaveWaitTimeout)
    save_fail("can't save a memfile: save timed out");
}

void MemfileFeature::load_fail(std::string_view msg) noexcept {
  clear_overrides();
  clear_post_load_jobs();
  platform::log_printf("memfile load: %.*s", static_cast<int>(msg.size()), msg.data());
  render::post_notice(msg);
  status_.clear();
  state_ = Idle{};
}

bool MemfileFeature::load_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  const auto& s = store().slots[idx];
  if (!s.occupied || !s.save_buf) {
    render::post_notice("that memfile is empty");
    return false;
  }
  end_camera_guard();
  if (!std::holds_alternative<Idle>(state_)) {
    render::post_notice("memfile is busy");
    return false;
  }
  if (gd_loading_banc() || warp_feature().pending()) {
    render::post_notice("a map is already loading");
    return false;
  }
  if (pause_menu_up()) {
    render::post_notice("can't load a memfile while the game is paused");
    return false;
  }
  const auto env = game::active_env();
  uptr mgr = 0;
  u32 buf_size = 0;
  if (!env.valid() || !gd_file0_desc(env, mgr, buf_size) || buf_size < s.save_buf.size()) {
    render::post_notice("can't load that memfile: game data not found");
    return false;
  }
  if (in_cutscene()) {
    if (!eventskip_feature().end_now()) {
      render::post_notice("can't load a memfile during a cutscene");
      return false;
    }
    platform::log_printf("memfile %u load: ending cutscene before loading", static_cast<unsigned>(idx + 1));
    CancelEvent ce{};
    ce.slot_idx = idx;
    ce.timeout.start(kEventCancelTimeout);
    state_ = ce;
    set_status("loading...");
    return true;
  }
  return start_load_now(idx);
}

// The fast in-place reload (ResetGimmick) when on the same map at the same age with Link alive;
// otherwise a silent map reload with GameData loaded once the reload has started.
bool MemfileFeature::start_load_now(usize idx) noexcept {
  clear_post_load_jobs();
  const auto env = game::active_env();
  const auto& s = store().slots[idx];
  auto gd = game::active_gamedata();
  if (!env.valid() || !gd)
    return false;

  const auto cur_map = gd->get_str(game::field::kCurrentMap);
  const auto cur_child = gd->get_bool(game::field::kIsChildhood);
  const auto hp = game::link_health();
  const bool alive = !hp || hp->cur.read().value_or(1) > 0;
  const bool fast = fast_reload_ && s.is_child.has_value() && game::link_actor() && cur_map &&
                    *cur_map == s.map.view() && cur_child && *cur_child == *s.is_child &&
                    !gd->get_bool(kFieldIsGameOver).value_or(false) && alive &&
                    gd->get_bool(kFieldReqResetGimmick).has_value();
  if (fast) {
    if (!request_gd_load(env, s)) {
      render::post_notice("can't load a memfile now: game data is busy");
      return false;
    }
    platform::log_printf("memfile %u load (fast ResetGimmick): %s", static_cast<unsigned>(idx + 1),
                         s.map.c_str());
    set_status("loading (fast)...");
    state_ = FastWaitGd{idx, 0};
    return true;
  }

  platform::log_printf("memfile %u load (full): %s at \"%s\"", static_cast<unsigned>(idx + 1),
                       s.map.c_str(), s.start.c_str());
  const std::string_view start_pt = s.start.empty() ? std::string_view{"StartPos_Default"} : s.start.view();
  warp_feature().start_warp(s.map.view(), start_pt, false, {}, true);
  if (!warp_feature().pending() && !warp_feature().requested()) {
    render::post_notice("can't load a memfile now: the game refused the map change");
    return false;
  }
  WaitLoading wl{};
  wl.slot_idx = idx;
  wl.old_actor = game::link_actor();
  saw_unload_ = false;
  state_ = wl;
  set_status("loading...");
  return true;
}

void MemfileFeature::trigger_reset_gimmick(usize idx) noexcept {
  const auto env = game::active_env();
  drop_link_held_actor();
  delete_spawned_held_actors();
  if (env.valid()) {
    reset_preactor_flags(env);
    patch_main_module(env);
  }
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    (void)gd->poke_int(kFieldResetGimmickOpt, 0);
    gd->set_int(kFieldResetGimmickOpt, 0);
    (void)gd->set_bool(kFieldReqResetGimmick, true);
  }
  state_ = FastWaitReset{idx, 0, false, 0};
}

void MemfileFeature::frame(FastWaitGd& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const int r = gd_load_result(env);
  if (r == 0) {
    if (f.frames > kGdLoadTimeout)
      load_fail("memfile load: game data timed out");
    return;
  }
  if (r < 0) {
    load_fail("memfile load: game data rejected");
    return;
  }
  const usize idx = f.slot_idx;
  const auto& s = store().slots[idx];
  if (session_)
    restore_session_fields(s);
  resync_after_gd_load(env);
  restore_vitals_and_gear(env, s);
  if (s.have_pos && move_link(s)) {
    sync_void_ring_during_load(env, s, true);
    set_status("loading: placing Link...");
    state_ = FastMovePre{idx, 0};
  } else {
    trigger_reset_gimmick(idx);
  }
}

void MemfileFeature::frame(FastMovePre& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const auto& s = store().slots[f.slot_idx];
  if (s.have_void_ring)
    sync_void_ring_during_load(env, s, false);
  if (link_at(s, f.frames) || f.frames >= kFastMoveTimeout)
    trigger_reset_gimmick(f.slot_idx);
  else if (f.frames % kFastMoveRetry == 0)
    (void)move_link(s);
}

// Until the gimmick reset request has come and gone, or the game has run a while unpaused.
void MemfileFeature::frame(FastWaitReset& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const auto& s = store().slots[f.slot_idx];
  if (s.have_void_ring && near_saved_pos(s))
    restore_void_ring(env, s);
  auto gd = game::active_gamedata();
  if (!gd || !gd->game_paused())
    ++f.unpaused_frames;
  const bool req = gd ? gd->get_bool(kFieldReqResetGimmick).value_or(false) : false;
  if (req)
    f.saw_req = true;
  const bool done = (f.frames >= 2 || f.saw_req) && !req;
  if (!done && f.unpaused_frames <= kResetTimeout)
    return;
  if (!done)
    platform::log_printf("memfile %u load: ResetGimmick timed out", static_cast<unsigned>(f.slot_idx + 1));
  clear_overrides();
  restore_vitals_and_gear(env, s);
  begin_move_or_actors(f.slot_idx, true);
}

// Until the map reload has started (the GameData load goes into it), or the warp was abandoned.
void MemfileFeature::frame(WaitLoading& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const auto& s = store().slots[f.slot_idx];
  auto& warp = warp_feature();
  if (!warp.pending() && !warp.requested()) {
    load_fail("memfile load: the map didn't reload");
    return;
  }
  if (!f.overrides_armed && !warp.pending()) {
    arm_load_overrides(s);
    clear_boot_event();
    f.overrides_armed = true;
  }
  if (gd_loading_banc() || game::link_actor() != f.old_actor) {
    if (!f.overrides_armed) {
      arm_load_overrides(s);
      f.overrides_armed = true;
    }
    clear_boot_event();
    if (!request_gd_load(env, s)) {
      load_fail("memfile load: game data load failed");
      return;
    }
    state_ = FullWaitGd{f.slot_idx, 0, f.old_actor};
  } else if (warp.abandoned() || f.frames > kLoadStartTimeout) {
    if (warp.pending())
      warp.cancel();
    load_fail("memfile load: the map didn't reload");
  }
}

void MemfileFeature::frame(FullWaitGd& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const int r = gd_load_result(env);
  if (r == 0) {
    if (f.frames > kGdLoadTimeout)
      load_fail("memfile load: game data timed out");
    return;
  }
  if (r < 0) {
    load_fail("memfile load: game data rejected");
    return;
  }
  const auto& s = store().slots[f.slot_idx];
  if (session_)
    restore_session_fields(s);
  resync_after_gd_load(env);
  if (s.have_time)
    (void)timeofday_feature().set_seconds(static_cast<f32>(s.time_sec));
  state_ = WaitArrival{f.slot_idx, 0, f.old_actor};
}

void MemfileFeature::frame(WaitArrival& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  const auto& s = store().slots[f.slot_idx];
  auto gd = game::active_gamedata();
  const auto map = gd ? gd->get_str(game::field::kCurrentMap) : std::nullopt;
  const uptr link = game::link_actor();
  if (!gd_loading_banc() && map && *map == s.map.view() && link &&
      (link != f.old_actor || saw_unload_)) {
    clear_overrides();
    if (s.have_void_ring && near_saved_pos(s))
      restore_void_ring(env, s);
    set_status("loading: placing Link...");
    state_ = WaitSettle{f.slot_idx, 0, 0};
  } else if (f.frames > kArrivalTimeout) {
    load_fail("memfile load: the map didn't finish loading");
  }
}

void MemfileFeature::frame(WaitSettle& f, const game::GameEnv& env) noexcept {
  ++f.frames;
  if (gd_loading_banc() || !game::link_actor()) {
    f.quiet_frames = 0;
    return;
  }
  const auto& s = store().slots[f.slot_idx];
  if (s.have_void_ring && near_saved_pos(s))
    restore_void_ring(env, s);
  f.quiet_frames = in_cutscene() ? 0 : f.quiet_frames + 1;
  if (f.quiet_frames < kQuietFrames && f.frames <= kSettleTimeout)
    return;
  if (f.quiet_frames < kQuietFrames)
    platform::log_printf("memfile %u load: an event still runs, moving Link anyway",
                         static_cast<unsigned>(f.slot_idx + 1));
  restore_vitals_and_gear(env, s);
  begin_move_or_actors(f.slot_idx, false);
}

void MemfileFeature::begin_move_or_actors(usize idx, bool fast) noexcept {
  const auto env = game::active_env();
  const auto& s = store().slots[idx];
  if (s.have_pos && move_link(s)) {
    if (env.valid())
      sync_void_ring_during_load(env, s, true);
    state_ = Moving{idx, fast, 0};
  } else if (s.have_pos) {
    platform::log_printf("memfile %u load: Link couldn't be moved to his position", static_cast<unsigned>(idx + 1));
    render::post_notice("memfile loaded, but Link couldn't be moved to his position");
    status_.clear();
    state_ = Idle{};
  } else {
    begin_actors_or_held(idx, fast);
  }
}

void MemfileFeature::frame(Moving& m, const game::GameEnv& env) noexcept {
  ++m.frames;
  const auto& s = store().slots[m.slot_idx];
  if (link_at(s, m.frames)) {
    if (env.valid())
      restore_link_extra(env, s);
    platform::log_printf("memfile %u loaded (Link placed after %u frames)",
                         static_cast<unsigned>(m.slot_idx + 1), m.frames);
    begin_actors_or_held(m.slot_idx, m.fast_reload);
  } else if (m.frames > kMoveTimeout) {
    load_fail("memfile loaded, but Link couldn't be moved to his position");
  } else {
    if (s.have_void_ring && env.valid())
      sync_void_ring_during_load(env, s, false);
    if (m.frames % kMoveRetryEvery == 0)
      (void)move_link(s);
  }
}

void MemfileFeature::begin_actors_or_held(usize idx, bool fast) noexcept {
  if (actors_ && store().slots[idx].have_actors)
    state_ = RestoreActors{idx, fast, 0};
  else
    begin_held_or_camera(idx, fast);
}

void MemfileFeature::begin_held_or_camera(usize idx, bool fast) noexcept {
  if (actors_ && store().slots[idx].held.valid) {
    begin_held_restore();
    state_ = RestoreHeld{idx, fast};
  } else {
    enter_camera_or_done(idx, fast);
  }
}

void MemfileFeature::frame(RestoreActors& ra) noexcept {
  const auto& s = store().slots[ra.slot_idx];
  const bool first = ra.pass == 0;
  const bool last = ra.pass + 1 >= kActorRestorePasses;
  // Link is kept at the saved spot while the held actor still has to be bound to him.
  if (s.held.valid && s.have_pos)
    (void)move_link(s);
  restore_actors_pass(s, first, last);
  ++ra.pass;
  if (last)
    begin_held_or_camera(ra.slot_idx, ra.fast_reload);
}

void MemfileFeature::frame(RestoreHeld& rh, const game::GameEnv& env) noexcept {
  const auto& s = store().slots[rh.slot_idx];
  if (s.have_pos)
    (void)move_link(s);
  if (step_held_restore(s, rh.slot_idx))
    return;
  if (env.valid())
    restore_link_extra(env, s);
  enter_camera_or_done(rh.slot_idx, rh.fast_reload);
}

void MemfileFeature::finish_load(usize idx, bool fast) noexcept {
  if (fast) {
    if (const auto env = game::active_env(); env.valid())
      refresh_warp_mgr(env, store().slots[idx]);
  }
  ++loads_done_;
  set_status("loaded");
  render::post_noticef("memfile %u loaded", static_cast<unsigned>(idx + 1));
  status_.clear();
}

// Starts the camera restore if the slot has one; otherwise the load is complete.
void MemfileFeature::enter_camera_or_done(usize idx, bool fast) noexcept {
  if (store().slots[idx].have_camera) {
    RestoreCamera rc{};
    rc.slot_idx = idx;
    rc.fast_reload = fast;
    state_ = rc;
    return;
  }
  finish_load(idx, fast);
  state_ = Idle{};
}

void MemfileFeature::finish_camera_restore(usize idx, bool fast, u32 reapplies) noexcept {
  if (fast) {
    finish_load(idx, true);
    state_ = Idle{};
    return;
  }
  if (reapplies == 0)
    finish_load(idx, false);
  CameraGuard cg{};
  cg.slot_idx = idx;
  cg.reapplies = reapplies;
  state_ = cg;
}

void MemfileFeature::handle_binds() noexcept {
  auto& binds = app::binds();
  const bool next = binds.triggered(app::Command::MemfileNext);
  if (next || binds.triggered(app::Command::MemfilePrev)) {
    active_slot_ = (active_slot_ + (next ? 1 : kMemfileSlots - 1)) % kMemfileSlots;
    std::array<char, 64> sbuf{};
    StringSink ss(sbuf);
    format_slot_text(active_slot_, ss);
    render::post_noticef("memfile slot %s", ss.view().data());
  } else if (binds.triggered(app::Command::MemfileSave)) {
    (void)save_slot(active_slot_);
  } else if (binds.triggered(app::Command::MemfileLoad)) {
    (void)load_slot(active_slot_);
  }
}

// Waits for the player camera to be drawn after a map load (an in-place load needn't), then writes
// the saved camera every frame until its look-at has settled, at least kCameraWriteFrames.
void MemfileFeature::frame(RestoreCamera& rc, const game::GameEnv& env) noexcept {
  if (!env.valid())
    return;
  const auto& s = store().slots[rc.slot_idx];
  if (rc.frames == 0) {
    ++rc.waited;
    if (!rc.fast_reload && !camera_drawn(env) && rc.waited <= kCameraWait)
      return;
    if (rc.fast_reload && rc.reapplies == 0)
      platform::log_printf("memfile %u load: camera target %s", static_cast<unsigned>(rc.slot_idx + 1),
                           camera_arrive(env) ? "reset as on arrival" : "not reset");
    if (const auto pose = game::CameraSteer::read_pose())
      rc.last_at = {static_cast<f32>(pose->at[0]), static_cast<f32>(pose->at[1]),
                    static_cast<f32>(pose->at[2])};
  }
  ++rc.frames;
  if (!apply_camera_state(env, s, rc.frames == 1))
    platform::log_printf("memfile %u load: the player camera wasn't found",
                         static_cast<unsigned>(rc.slot_idx + 1));
  bool settled = true;
  if (const auto pose = game::CameraSteer::read_pose()) {
    const f32 ax = static_cast<f32>(pose->at[0]);
    const f32 ay = static_cast<f32>(pose->at[1]);
    const f32 az = static_cast<f32>(pose->at[2]);
    const f32 gap =
        std::max({std::fabs(ax - s.view[3]), std::fabs(ay - s.view[4]), std::fabs(az - s.view[5])});
    const f32 moved = std::max({std::fabs(ax - rc.last_at[0]), std::fabs(ay - rc.last_at[1]),
                                std::fabs(az - rc.last_at[2])});
    rc.last_at = {ax, ay, az};
    settled = gap <= kCameraNear || (rc.frames > 1 && moved <= kCameraStill);
  }
  if ((rc.frames >= kCameraWriteFrames && settled) || rc.frames >= kCameraSettleMax)
    finish_camera_restore(rc.slot_idx, rc.fast_reload, rc.reapplies);
}

// After a full load: the new map can turn the camera back to its default; the restore is run
// again when it does, a few times at most.
void MemfileFeature::frame(CameraGuard& cg, const game::GameEnv& /*env*/) noexcept {
  ++cg.frames;
  if (cg.reapplies < kCameraGuardReapplies && camera_angle_exceeded(store().slots[cg.slot_idx])) {
    platform::log_printf("memfile %u load: camera turned away %u frames after the restore, put back",
                         static_cast<unsigned>(cg.slot_idx + 1), cg.frames);
    RestoreCamera rc{};
    rc.slot_idx = cg.slot_idx;
    rc.reapplies = cg.reapplies + 1;
    rc.frames = 0;
    rc.waited = kCameraWait;
    state_ = rc;
    return;
  }
  if (cg.frames > kCameraGuardFrames)
    state_ = Idle{};
}

void MemfileFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open)
    handle_binds();
  const auto env = game::active_env();
  if (inflight_save_ && env.valid()) {
    uptr mgr = 0;
    u32 buf_size = 0;
    const uptr desc0 = gd_file0_desc(env, mgr, buf_size);
    if (!desc0 || !(env.mem->read<u8>(desc0 + kGdDescFlags).value_or(0) & kGdFlagSaveWork))
      inflight_save_.reset();
  }
  step_post_load_jobs(store().slots);
  if (std::holds_alternative<Idle>(state_))
    return;
  if (gd_loading_banc() || !game::link_actor())
    saw_unload_ = true;
  // Each state's frame() may replace state_ last thing, after its last use of the state.
  std::visit(Overloaded{
                 [](Idle&) noexcept {},
                 [&](SavingGd& s) noexcept { frame(s, env); },
                 [&](CancelEvent& ce) noexcept {
                   if (!in_cutscene()) {
                     if (!start_load_now(ce.slot_idx)) {
                       status_.clear();
                       state_ = Idle{};
                     }
                   } else if (ce.timeout.tick()) {
                     load_fail("can't load a memfile: cutscene didn't end");
                   }
                 },
                 [&](FastWaitGd& s) noexcept { frame(s, env); },
                 [&](FastMovePre& s) noexcept { frame(s, env); },
                 [&](FastWaitReset& s) noexcept { frame(s, env); },
                 [&](WaitLoading& s) noexcept { frame(s, env); },
                 [&](FullWaitGd& s) noexcept { frame(s, env); },
                 [&](WaitArrival& s) noexcept { frame(s, env); },
                 [&](WaitSettle& s) noexcept { frame(s, env); },
                 [&](Moving& s) noexcept { frame(s, env); },
                 [&](RestoreActors& s) noexcept { frame(s); },
                 [&](RestoreHeld& s) noexcept { frame(s, env); },
                 [&](RestoreCamera& s) noexcept { frame(s, env); },
                 [&](CameraGuard& s) noexcept { frame(s, env); },
             },
             state_);
}

// --- SD card export/import ---------------------------------------------------------------------

bool MemfileFeature::export_slot(usize idx, platform::IFileSystem& fs, std::string_view path,
                                 std::string_view name) noexcept {
  if (idx >= kMemfileSlots || !store().slots[idx].occupied) {
    render::post_notice("that memfile is empty");
    return false;
  }
  if (fs.open_scoped_file(path, platform::OpenMode::Read).has_value()) {
    render::post_notice("there's already a memfile with that name");
    return false;
  }
  auto buf = encode_szm_alloc(store().slots[idx], name, active_game_version(), PACKAGE_VERSION, g_memfile_pool);
  if (!buf) {
    set_status(szm_error_message(buf.error()));
    render::post_notice(szm_error_message(buf.error()));
    return false;
  }
  (void)platform::ensure_dir_path(fs, kSzmDir);
  if (!fs.write_file(path, buf->span()).has_value()) {
    set_status("couldn't write memfile");
    render::post_notice("couldn't write the memfile to the SD card");
    return false;
  }
  set_status("exported");
  FixedString<48> nbuf{};
  nbuf.assign(name);
  render::post_noticef("memfile %u exported as %s", static_cast<unsigned>(idx + 1), nbuf.c_str());
  return true;
}

bool MemfileFeature::import_slot(usize idx, platform::IFileSystem& fs,
                                 std::string_view path) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  // The decode goes into the staging slot (not a ~11 KiB local): it's only in use while a save
  // is being captured.
  end_camera_guard();
  if (busy()) {
    render::post_notice("memfile is busy");
    return false;
  }
  auto fail = [this](std::string_view msg) noexcept {
    set_status(msg);
    render::post_notice(msg);
    return false;
  };
  auto file = fs.open_scoped_file(path, platform::OpenMode::Read);
  if (!file.has_value())
    return fail("couldn't open that memfile");
  const auto fsize = file->size();
  if (!fsize.has_value() || *fsize <= 0 || *fsize > static_cast<i64>(kGdMaxSaveBuf + (1u << 20)))
    return fail("couldn't read that memfile");
  auto buf = MemfileBuf::alloc(g_memfile_pool, static_cast<usize>(*fsize));
  if (!buf)
    return fail(szm_error_message(SzmError::OutOfMemory));
  const auto n = file->read_at(0, buf.span());
  if (!n.has_value())
    return fail("couldn't read that memfile");
  auto& loaded = store().staging;
  loaded.clear();
  auto res = decode_szm({buf.data(), *n}, loaded, active_game_version(), g_memfile_pool);
  if (!res.has_value() && res.error() == SzmError::OutOfMemory && store().slots[idx].occupied) {
    store().slots[idx].clear();
    loaded.clear();
    res = decode_szm({buf.data(), *n}, loaded, active_game_version(), g_memfile_pool);
  }
  if (!res.has_value()) {
    loaded.clear();
    return fail(szm_error_message(res.error()));
  }
  store().slots[idx] = std::move(loaded);
  loaded.clear();
  set_status("imported");
  return true;
}

// --- Settings & Remote -------------------------------------------------------------------------

void MemfileFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("memfile_fast_reload", fast_reload_);
  s.visit("memfile_session", session_);
  s.visit("memfile_actors", actors_);
}

bool MemfileFeature::remote_memfile(std::string_view args, StringSink& out) noexcept {

  const auto next_tok = [](std::string_view& s) noexcept { return next_token(s); };

  auto sub = next_tok(args);
  auto parse_slot = [&](std::string_view tok) noexcept -> usize {
    if (tok.empty())
      return active_slot_;
    const int n = static_cast<int>(tok[0] - '1');
    return (n >= 0 && n < static_cast<int>(kMemfileSlots)) ? static_cast<usize>(n) : active_slot_;
  };

  if (sub == "save") {
    const usize idx = parse_slot(next_tok(args));
    out.cat(save_slot(idx) ? "ok" : "err");
    return true;
  }
  if (sub == "load") {
    const usize idx = parse_slot(next_tok(args));
    out.cat(load_slot(idx) ? "ok" : "err");
    return true;
  }
  if (sub == "slot") {
    auto tok = next_tok(args);
    if (!tok.empty())
      active_slot_ = parse_slot(tok);
    out.cat(static_cast<i64>(active_slot_ + 1));
    return true;
  }
  if (sub == "status") {
    out.cat(status_.empty() ? "idle" : status_.view());
    return true;
  }
  if (sub == "clear") {
    clear_slot(parse_slot(next_tok(args)));
    out.cat("ok");
    return true;
  }
  const std::pair<std::string_view, bool*> toggles[] = {
      {"fast", &fast_reload_}, {"session", &session_}, {"actors", &actors_}};
  for (const auto& [key, flag] : toggles) {
    if (sub != key)
      continue;
    const auto tok = next_tok(args);
    if (!tok.empty())
      *flag = (tok != "0" && tok != "off");
    out.cat(*flag ? "on" : "off");
    return true;
  }
  out.cat("usage: memfile <save|load|slot|clear|status|fast|session|actors> [1-5]");
  return true;
}

std::span<const app::FeatureVerb> MemfileFeature::remote_verbs() const noexcept {
  static constexpr std::array kVerbs{app::feature_verb("memfile", &MemfileFeature::remote_memfile)};
  return kVerbs;
}

}  // namespace gz::features
