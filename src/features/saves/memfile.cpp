#include "features/saves/memfile.hpp"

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
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/scene/eventskip.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/timeofday.hpp"
#include "features/scene/warp.hpp"
#include "game/camera.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"
#include "render/cpu_ui.hpp"

extern "C" {
#include "game/generated/memfilefields.h"
}

#ifndef PACKAGE_VERSION
#define PACKAGE_VERSION "dev"
#endif

namespace gz::features {

namespace {

// GameDataMgr file 0 descriptor offsets.
constexpr u32 kGdMgrFileCount = 0xCC0u;
constexpr u32 kGdMgrFilesPtr = 0xCC8u;
constexpr u32 kGdDescStride = 0x80u;
constexpr u32 kGdDescBufSize = 0x50u;
constexpr u32 kGdDescWritten = 0x58u;
constexpr u32 kGdDescFlags = 0x78u;
constexpr u8 kGdFlagSaveWork = 0x04u;

// GameData field hashes.
constexpr u32 kFieldStartPos = murmur3("CurrentStartPosName");
constexpr u32 kFieldIsLoadingBanc = 0xEF2B60C2u;
constexpr u32 kFieldMagic = 0x76B18200u;
constexpr u32 kFieldReqResetGimmick = 0x3FC35576u;
constexpr u32 kFieldAlreadyResetLoad = 0x8CD71F3Au;
constexpr u32 kFieldOverrideTraverse = 0x7325CE62u;
constexpr u32 kFieldOverrideTraversePos = 0x527FA715u;
constexpr u32 kFieldFwBanc = 0xB09FBD99u;
constexpr u32 kFieldFwPos = 0xBEB37B31u;

// Scene & component offsets (same on 1.0.0 and 1.1.1).
constexpr u32 kSceneCurrent = 0x1F0u;
constexpr u32 kSceneCount = 0x50u;
constexpr u32 kSceneComponents = 0x58u;
constexpr usize kSceneAutoSave = 12;
constexpr usize kSceneMinigame = 18;
constexpr usize kSceneTimer = 19;
constexpr usize kSceneWarpMgr = 22;

constexpr u32 kAutoSaveSlotB = 0x178u;
constexpr u32 kAutoSaveSlotA = 0x198u;

constexpr u32 kActorComps = 0x270u;
constexpr u32 kPlayerComponent = 0x348u;
constexpr u32 kBaseComponent = 0x2B8u;
constexpr u32 kProbeComponent = 0x460u;

constexpr u32 kPlayerRestart = 0x18A4u;
constexpr u32 kPlayerFallOrig = 0x18D4u;
constexpr u32 kPlayerFallPeak = 0x18E0u;
constexpr u32 kPlayerJsHeight = 0x18E8u;
constexpr u32 kPlayerFallDist = 0x190Cu;
constexpr u32 kBaseFallOrig = 0x1898u;
constexpr u32 kBaseFallDist = 0x189Cu;

constexpr u32 kPlayerNayruLeft = 0x1094u;
constexpr u32 kPlayerNayruTotal = 0x1098u;

constexpr u32 kProbePos = 0xE0u;
constexpr u32 kProbeCRecords = 0x950u;
constexpr u32 kProbeCRecBytes = 0x240u;
constexpr u32 kProbeCMaxLevel = 0xB90u;
constexpr u32 kProbeCOrigin = 0xB94u;
constexpr u32 kProbeCPoint = 0xBA0u;
constexpr u32 kProbeCCell = 0xBACu;
constexpr u32 kProbeCFace = 0xBB8u;
constexpr u32 kProbeCHit = 0xBBCu;
constexpr u32 kProbeCExtraFlg = 0xBC0u;
constexpr u32 kProbeCExtraCnt = 0xD48u;
constexpr u32 kProbeCDist3 = 0x1158u;
constexpr u32 kProbeCDist2 = 0x115Cu;
constexpr u32 kProbeCPhase = 0x1160u;
constexpr usize kProbeMapSize = 0x1168u;
constexpr u32 kPlayerGndFlags = 0x13D0u;
constexpr u32 kPlayerGndFar = 0x2000000u;

// Camera state offsets.
constexpr u32 kCameraBegin = 0x450u;
constexpr u32 kCameraTurnOff = 0x7F0u;
constexpr u32 kMainCodeSize = 0x3C80000u;

// Timeouts & frame thresholds.
constexpr u32 kSaveWaitTimeout = 180u;
constexpr u32 kEventCancelTimeout = 5u * kGameFps;
constexpr u32 kGdLoadTimeout = 120u;
constexpr u32 kResetTimeout = 180u;
constexpr u32 kArrivalTimeout = 60u * kGameFps;
constexpr u32 kQuietFrames = 3u;
constexpr u32 kActorRestorePasses = 4u;
constexpr u32 kCameraWriteFrames = 10u;
constexpr u32 kCameraSettleMax = kGameFps;
constexpr u32 kCameraGuardFrames = 4u * kGameFps;
constexpr u32 kCameraGuardReapplies = 3u;
constexpr f32 kCameraNear = 0.1f;
constexpr f32 kCameraStill = 0.01f;
constexpr f32 kCameraTurnedDeg = 5.0f;

constexpr std::string_view kSzmDir = "ootgz:/sloperinaGZ/memfiles";
constexpr std::string_view kSzmExt = ".szm";

constinit MemfileFeature g_memfile{};

// Scratch buffer for capturing session fields before allocating exact PoolBuf.
constinit std::array<SessionScalar, 1024> g_scalar_scratch{};

bool finite_f32(f32 v) noexcept {
  return v == v && v > -1e9f && v < 1e9f;
}

bool finite_vec3(const std::array<f32, 3>& v) noexcept {
  return finite_f32(v[0]) && finite_f32(v[1]) && finite_f32(v[2]);
}

uptr gd_file0_desc(const game::GameEnv& env, uptr& mgr_out, u32& buf_size_out) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return 0;
  const uptr mgr = gd->manager();
  if (!mgr)
    return 0;
  auto& mem = *env.mem;
  auto count = mem.read<u32>(mgr + kGdMgrFileCount);
  auto files = mem.read_ptr(mgr + kGdMgrFilesPtr);
  if (!count || *count == 0 || !files || (*files & 7u) != 0 ||
      !mem.is_mapped(*files, kGdDescStride, platform::MemPerm::ReadWrite)) {
    return 0;
  }
  auto buf_size = mem.read<u32>(*files + kGdDescBufSize);
  if (!buf_size || *buf_size < 64u || *buf_size > kGdMaxSaveBuf)
    return 0;
  mgr_out = mgr;
  buf_size_out = *buf_size;
  return *files;
}

void world_hook(const game::GameEnv& env, u32 fn_off) noexcept {
  if (!env.build->wm_ptr || !fn_off)
    return;
  auto holder = env.mem->read_ptr(env.main_base + env.build->wm_ptr);
  if (!holder || *holder < 0x1000u)
    return;
  auto wm = env.mem->read_ptr(*holder);
  if (!wm || *wm < 0x1000u)
    return;
  game::call_game<void(uptr)>(env.main_base, fn_off, *wm);
}

void navi_on_load(const game::GameEnv& env) noexcept {
  if (!env.build->navi_scene_ptr || !env.build->navi_get || !env.build->navi_on_load)
    return;
  auto holder = env.mem->read_ptr(env.main_base + env.build->navi_scene_ptr);
  if (!holder || *holder < 0x1000u)
    return;
  auto scene = env.mem->read_ptr(*holder);
  if (!scene || *scene < 0x1000u)
    return;
  const uptr navi = game::call_game<uptr(uptr)>(env.main_base, env.build->navi_get, *scene);
  if (navi >= 0x1000u)
    game::call_game<void(uptr)>(env.main_base, env.build->navi_on_load, navi);
}

uptr find_scene_component(const game::GameEnv& env, usize index) noexcept {
  if (!env.build->scene_mgr_ptr)
    return 0;
  auto& mem = *env.mem;
  auto scene_mgr = mem.read_ptr(env.main_base + env.build->scene_mgr_ptr);
  if (!scene_mgr || *scene_mgr < 0x1000u)
    return 0;
  auto scene = mem.read_ptr(*scene_mgr + kSceneCurrent);
  if (!scene || *scene < 0x1000u)
    return 0;
  auto count = mem.read<u32>(*scene + kSceneCount);
  if (!count || *count <= index)
    return 0;
  auto comps = mem.read_ptr(*scene + kSceneComponents);
  if (!comps || (*comps & 7u) != 0)
    return 0;
  auto comp = mem.read_ptr(*comps + index * sizeof(uptr));
  return (comp && (*comp & 7u) == 0) ? *comp : 0;
}

void resync_scene_gd_component(const game::GameEnv& env, usize index, u32 vt_off) noexcept {
  if (!vt_off)
    return;
  const uptr m = find_scene_component(env, index);
  if (!m)
    return;
  const uptr vt = env.main_base + vt_off;
  if (env.mem->read_ptr(m).value_or(0) != vt)
    return;
  auto slot6 = env.mem->read_ptr(vt + 6u * 8u);
  if (!slot6 || *slot6 < env.main_base || *slot6 >= env.main_base + kMainCodeSize)
    return;
  static constexpr std::array<u8, 0x20> kEverything{};
  auto fn = reinterpret_cast<void (*)(uptr, const void*)>(*slot6);
  fn(m, kEverything.data());
}

void refresh_warp_mgr(const game::GameEnv& env) noexcept {
  if (!env.build->vt_warp_mgr)
    return;
  const uptr m = find_scene_component(env, kSceneWarpMgr);
  if (!m)
    return;
  const uptr vt = env.main_base + env.build->vt_warp_mgr;
  if (!env.mem->is_mapped(m, 0xD0u, platform::MemPerm::ReadWrite) ||
      env.mem->read_ptr(m).value_or(0) != vt) {
    return;
  }
  auto slot6 = env.mem->read_ptr(vt + 6u * 8u);
  if (slot6 && *slot6 >= env.main_base && *slot6 < env.main_base + kMainCodeSize) {
    static constexpr std::array<u8, 0x20> kEverything{};
    auto fn = reinterpret_cast<void (*)(uptr, const void*)>(*slot6);
    fn(m, kEverything.data());
  }
  if (env.build->warp_mgr_place) {
    if (auto gd = game::active_gamedata(); gd.has_value()) {
      auto cur_map = gd->get_str(game::field::kCurrentMap);
      auto fw_map = gd->get_str(kFieldFwBanc);
      if (cur_map && fw_map && !fw_map->empty() && *cur_map == fw_map->view()) {
        if (auto pos = gd->get_vec3(kFieldFwPos); pos.has_value()) {
          game::call_game<void(uptr, f32, f32, f32)>(env.main_base, env.build->warp_mgr_place, m,
                                                     pos->x, pos->y, pos->z);
        }
      }
    }
  }
}

void reset_preactor_flags(const game::GameEnv& env) noexcept {
  if (!env.build->preactor_update_flags)
    return;
  u8 yes = 1;
  std::array<u64, 10> node{};
  node[4] = reinterpret_cast<u64>(&yes);
  node[5] = reinterpret_cast<u64>(&yes);
  node[6] = reinterpret_cast<u64>(&yes);
  node[7] = reinterpret_cast<u64>(&yes);
  node[8] = reinterpret_cast<u64>(&yes);
  game::call_game<void(void*)>(env.main_base, env.build->preactor_update_flags, node.data());
}

bool player_and_base_components(const game::GameEnv& env, uptr& player_out,
                                uptr& base_out) noexcept {
  const uptr link = game::link_actor();
  if (!link)
    return false;
  auto& mem = *env.mem;
  auto comps = mem.read_ptr(link + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return false;
  auto player = mem.read_ptr(*comps + kPlayerComponent);
  auto base = mem.read_ptr(*comps + kBaseComponent);
  if (!player || !base || (*player & 7u) != 0 || (*base & 7u) != 0)
    return false;
  if (!mem.is_mapped(*player, 0x1914u, platform::MemPerm::ReadWrite) ||
      !mem.is_mapped(*base, 0x18A4u, platform::MemPerm::ReadWrite)) {
    return false;
  }
  if (mem.read_ptr(*player + 0x18u).value_or(0) != link ||
      mem.read_ptr(*base + 0x1340u).value_or(0) != link) {
    return false;
  }
  player_out = *player;
  base_out = *base;
  return true;
}

uptr probe_component(const game::GameEnv& env) noexcept {
  const uptr link = game::link_actor();
  if (!link)
    return 0;
  auto& mem = *env.mem;
  auto comps = mem.read_ptr(link + kActorComps);
  if (!comps || (*comps & 7u) != 0)
    return 0;
  auto probe = mem.read_ptr(*comps + kProbeComponent);
  if (!probe || (*probe & 7u) != 0 ||
      !mem.is_mapped(*probe, kProbeMapSize, platform::MemPerm::ReadWrite)) {
    return 0;
  }
  return *probe;
}

uptr global_random_ptr(const game::GameEnv& env) noexcept {
  if (!env.build->global_random_ptr)
    return 0;
  auto p = env.mem->read_ptr(env.main_base + env.build->global_random_ptr);
  if (!p || (*p & 7u) != 0 || !env.mem->is_mapped(*p, 16u, platform::MemPerm::ReadWrite))
    return 0;
  return *p;
}

void capture_session_fields(MemfileSlot& st, MemfilePool& pool) noexcept {
  st.s_scalars.reset();
  st.s_scalar_count = 0;
  st.s_strs.reset();
  st.s_str_count = 0;

  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;

  u32 n = 0;
  const int total = memfilefields_count < static_cast<int>(g_scalar_scratch.size())
                        ? memfilefields_count
                        : static_cast<int>(g_scalar_scratch.size());
  for (int i = 0; i < total; ++i) {
    const u32 hash = memfilefields[i].hash;
    SessionScalar sc{};
    sc.hash = hash;
    if (auto b = gd->get_bool(hash); b.has_value()) {
      sc.kind = static_cast<u8>(SessionKind::Bool);
      sc.width = 1;
      sc.val[0] = *b ? 1u : 0u;
      g_scalar_scratch[n++] = sc;
    } else if (auto v = gd->get_int(hash); v.has_value()) {
      sc.kind = static_cast<u8>(SessionKind::Int);
      sc.width = 4;
      std::memcpy(sc.val.data(), &*v, 4);
      g_scalar_scratch[n++] = sc;
    } else if (auto f = gd->get_float(hash); f.has_value()) {
      sc.kind = static_cast<u8>(SessionKind::Float);
      sc.width = 4;
      std::memcpy(sc.val.data(), &*f, 4);
      g_scalar_scratch[n++] = sc;
    } else if (auto e = gd->get_enum(hash); e.has_value()) {
      sc.kind = static_cast<u8>(SessionKind::Enum);
      sc.width = 4;
      std::memcpy(sc.val.data(), &*e, 4);
      g_scalar_scratch[n++] = sc;
    }
  }
  if (n > 0) {
    st.s_scalars = MemfileBuf::alloc_array<SessionScalar>(pool, n);
    if (st.s_scalars) {
      std::memcpy(st.s_scalars.data(), g_scalar_scratch.data(), n * sizeof(SessionScalar));
      st.s_scalar_count = n;
    }
  }
}

void restore_session_fields(const MemfileSlot& st) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return;
  if (st.s_scalars && st.s_scalar_count > 0) {
    const auto* arr = st.s_scalars.as<SessionScalar>();
    for (u32 i = 0; i < st.s_scalar_count; ++i) {
      const auto& sc = arr[i];
      switch (static_cast<SessionKind>(sc.kind)) {
        case SessionKind::Bool:
          (void)gd->set_bool(sc.hash, sc.val[0] != 0);
          break;
        case SessionKind::Int: {
          i32 v = 0;
          std::memcpy(&v, sc.val.data(), 4);
          (void)gd->set_int(sc.hash, v);
          break;
        }
        case SessionKind::Float: {
          f32 v = 0.0f;
          std::memcpy(&v, sc.val.data(), 4);
          (void)gd->set_float(sc.hash, v);
          break;
        }
        case SessionKind::Enum: {
          u32 v = 0;
          std::memcpy(&v, sc.val.data(), 4);
          (void)gd->set_enum(sc.hash, v);
          break;
        }
        case SessionKind::Vec3: {
          Vec3 v{};
          std::memcpy(&v, sc.val.data(), 12);
          (void)gd->set_vec3(sc.hash, v);
          break;
        }
        default:
          break;
      }
    }
  }
  if (st.s_strs && st.s_str_count > 0) {
    const auto* arr = st.s_strs.as<SessionStr>();
    for (u32 i = 0; i < st.s_str_count; ++i) {
      (void)gd->set_str(arr[i].hash, std::string_view(arr[i].val.data()));
    }
  }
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
    st.fall[0] = mem.read<f32>(player + kPlayerFallOrig).value_or(0.0f);
    st.fall[1] = mem.read<f32>(player + kPlayerFallPeak).value_or(0.0f);
    st.fall[2] = mem.read<f32>(player + kPlayerJsHeight).value_or(0.0f);
    st.fall[3] = mem.read<f32>(player + kPlayerFallDist).value_or(0.0f);
    st.fall[4] = mem.read<f32>(base + kBaseFallOrig).value_or(0.0f);
    st.fall[5] = mem.read<f32>(base + kBaseFallDist).value_or(0.0f);
    st.have_fall = true;

    if (mem.read_bytes(player + kPlayerRestart, st.player_restart))
      st.have_restart = true;

    auto nl = mem.read<f32>(player + kPlayerNayruLeft);
    auto nt = mem.read<f32>(player + kPlayerNayruTotal);
    if (nl && nt && finite_f32(*nl) && finite_f32(*nt)) {
      st.nayru_left = *nl;
      st.nayru_total = *nt;
      st.have_nayru = true;
    }
  }

  if (uptr autosave = find_scene_component(env, kSceneAutoSave);
      autosave && env.build->vt_autosave &&
      mem.is_mapped(autosave, kAutoSaveSlotA + kSavePosSlotBytes, platform::MemPerm::ReadWrite) &&
      mem.read_ptr(autosave).value_or(0) == env.main_base + env.build->vt_autosave) {
    if (mem.read_bytes(autosave + kAutoSaveSlotA, st.savepos_a) &&
        mem.read_bytes(autosave + kAutoSaveSlotB, st.savepos_b)) {
      st.have_savepos = true;
    }
  }

  if (uptr rng = global_random_ptr(env)) {
    if (mem.read_bytes(rng, {reinterpret_cast<u8*>(st.rng.data()), sizeof(st.rng)}) &&
        (st.rng[0] | st.rng[1] | st.rng[2] | st.rng[3]) != 0) {
      st.have_rng = true;
    }
  }

  if (uptr probe = probe_component(env)) {
    st.void_ring_hit = mem.read<u8>(probe + kProbeCHit).value_or(0) & 1u;
    (void)mem.read_bytes(probe + kProbeCPoint, {reinterpret_cast<u8*>(st.void_ring_point.data()), 12});
    (void)mem.read_bytes(probe + kProbeCOrigin,
                         {reinterpret_cast<u8*>(st.void_ring_origin.data()), 12});
    (void)mem.read_bytes(probe + kProbeCCell, {reinterpret_cast<u8*>(st.void_ring_cell.data()), 12});
    st.void_ring_face = mem.read<i32>(probe + kProbeCFace).value_or(0);
    st.void_ring_phase = mem.read<u32>(probe + kProbeCPhase).value_or(0) % 10u;
    st.have_void_ring =
        !st.void_ring_hit || (finite_vec3(st.void_ring_point) && finite_vec3(st.void_ring_origin));
  }
}

void restore_link_extra(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  auto& mem = *env.mem;
  const uptr link = game::link_actor();
  uptr player = 0, base = 0;
  const bool have_pb = player_and_base_components(env, player, base);

  if (st.have_fall && have_pb) {
    (void)mem.write<f32>(player + kPlayerFallOrig, st.fall[0]);
    (void)mem.write<f32>(player + kPlayerFallPeak, st.fall[1]);
    (void)mem.write<f32>(player + kPlayerJsHeight, st.fall[2]);
    (void)mem.write<f32>(player + kPlayerFallDist, st.fall[3]);
    (void)mem.write<f32>(base + kBaseFallOrig, st.fall[4]);
    (void)mem.write<f32>(base + kBaseFallDist, st.fall[5]);
  } else if (link) {
    (void)game::cct_clear_fall_distance(link);
  }

  if (st.have_restart && have_pb)
    (void)mem.write_bytes(player + kPlayerRestart, st.player_restart);

  if (st.have_nayru && have_pb) {
    if (st.nayru_left <= 0.0f && env.build->player_nayru_reset) {
      game::call_game<void(uptr)>(env.main_base, env.build->player_nayru_reset, player);
    } else {
      (void)mem.write<f32>(player + kPlayerNayruLeft, st.nayru_left);
      (void)mem.write<f32>(player + kPlayerNayruTotal, st.nayru_total);
    }
  }

  if (st.have_savepos) {
    if (uptr autosave = find_scene_component(env, kSceneAutoSave);
        autosave && env.build->vt_autosave &&
        mem.is_mapped(autosave, kAutoSaveSlotA + kSavePosSlotBytes, platform::MemPerm::ReadWrite) &&
        mem.read_ptr(autosave).value_or(0) == env.main_base + env.build->vt_autosave) {
      (void)mem.write_bytes(autosave + kAutoSaveSlotA, st.savepos_a);
      (void)mem.write_bytes(autosave + kAutoSaveSlotB, st.savepos_b);
    }
  }

  if (st.have_rng && (st.rng[0] | st.rng[1] | st.rng[2] | st.rng[3]) != 0) {
    if (uptr rng = global_random_ptr(env))
      (void)mem.write_bytes(rng, {reinterpret_cast<const u8*>(st.rng.data()), sizeof(st.rng)});
  }

  if (st.have_void_ring) {
    if (uptr probe = probe_component(env)) {
      std::array<u8, kProbeCRecBytes> zeros{};
      (void)mem.write_bytes(probe + kProbeCRecords, zeros);
      (void)mem.write<i32>(probe + kProbeCMaxLevel, -1);
      (void)mem.write<u32>(probe + kProbeCExtraFlg, 0u);
      (void)mem.write<i32>(probe + kProbeCExtraCnt, -1);
      (void)mem.write<u8>(probe + kProbeCHit, st.void_ring_hit & 1u);
      (void)mem.write_bytes(probe + kProbeCPoint,
                            {reinterpret_cast<const u8*>(st.void_ring_point.data()), 12});
      (void)mem.write_bytes(probe + kProbeCOrigin,
                            {reinterpret_cast<const u8*>(st.void_ring_origin.data()), 12});
      (void)mem.write_bytes(probe + kProbeCCell,
                            {reinterpret_cast<const u8*>(st.void_ring_cell.data()), 12});
      (void)mem.write<i32>(probe + kProbeCFace, st.void_ring_face);
      (void)mem.write<u32>(probe + kProbeCPhase, st.void_ring_phase % 10u);
      if (have_pb) {
        if (auto gf = mem.read<u32>(player + kPlayerGndFlags))
          (void)mem.write<u32>(player + kPlayerGndFlags, *gf & ~kPlayerGndFar);
      }
      if (st.void_ring_hit) {
        std::array<f32, 3> qpos{};
        if (mem.read_bytes(probe + kProbePos, {reinterpret_cast<u8*>(qpos.data()), 12})) {
          const f32 dx = qpos[0] - st.void_ring_point[0];
          const f32 dy = qpos[1] - st.void_ring_point[1];
          const f32 dz = qpos[2] - st.void_ring_point[2];
          (void)mem.write<f32>(probe + kProbeCDist3, __builtin_sqrtf(dx * dx + dy * dy + dz * dz));
          (void)mem.write<f32>(probe + kProbeCDist2, __builtin_sqrtf(dx * dx + dz * dz));
        }
      }
    }
  }

  if (st.have_vel && link)
    (void)game::cct_set_velocity(link, st.vel);
}

uptr resolve_camera_component(const game::GameEnv& env) noexcept {
  if (!env.build->player_camera_component || !env.build->player_camera_state)
    return 0;
  auto try_actor = [&](uptr actor) noexcept -> uptr {
    if (!actor || (actor & 7u) != 0 ||
        !env.mem->is_mapped(actor + kActorComps, 8u, platform::MemPerm::Read)) {
      return 0;
    }
    auto comps = env.mem->read_ptr(actor + kActorComps);
    if (!comps || (*comps & 7u) != 0 ||
        !env.mem->is_mapped(*comps + env.build->player_camera_component, 8u,
                            platform::MemPerm::Read)) {
      return 0;
    }
    auto comp = env.mem->read_ptr(*comps + env.build->player_camera_component);
    const usize state_span = env.build->player_camera_state + kCameraBegin + kCameraBytes;
    const usize need = state_span > kCameraCompHead ? state_span : kCameraCompHead;
    if (!comp || (*comp & 7u) != 0 ||
        !env.mem->is_mapped(*comp, need, platform::MemPerm::ReadWrite)) {
      return 0;
    }
    auto vt = env.mem->read_ptr(*comp);
    if (!vt || *vt < env.main_base || (*vt - env.main_base) >= 0x5000000u)
      return 0;
    return *comp;
  };
  return try_actor(game::link_actor());
}

uptr resolve_camera_state(const game::GameEnv& env) noexcept {
  if (!env.build->player_camera_state)
    return 0;
  const uptr comp = resolve_camera_component(env);
  if (!comp)
    return 0;
  const uptr st = comp + env.build->player_camera_state;
  if (!env.mem->is_mapped(st + kCameraBegin, kCameraBytes, platform::MemPerm::ReadWrite))
    return 0;
  return st;
}

void capture_camera_state(const game::GameEnv& env, MemfileSlot& st) noexcept {
  st.have_camera = false;
  st.have_component = false;
  st.camera_actions = 0;
  if (auto pose = game::CameraSteer::read_pose(); pose.has_value()) {
    st.view[0] = static_cast<f32>(pose->eye[0]);
    st.view[1] = static_cast<f32>(pose->eye[1]);
    st.view[2] = static_cast<f32>(pose->eye[2]);
    st.view[3] = static_cast<f32>(pose->at[0]);
    st.view[4] = static_cast<f32>(pose->at[1]);
    st.view[5] = static_cast<f32>(pose->at[2]);
  }
  if (uptr cs = resolve_camera_state(env)) {
    if (env.mem->read_bytes(cs + kCameraBegin, st.camera))
      st.have_camera = true;
  }
  if (uptr comp = resolve_camera_component(env)) {
    if (env.mem->is_mapped(comp, kCameraCompHead, platform::MemPerm::Read) &&
        env.mem->read_bytes(comp, st.comp_head) &&
        env.mem->is_mapped(comp + kCameraTurnOff, kCameraTurnBytes, platform::MemPerm::Read) &&
        env.mem->read_bytes(comp + kCameraTurnOff, st.comp_turn)) {
      st.have_component = true;
    }
  }
}

void apply_camera_state(const game::GameEnv& env, const MemfileSlot& st) noexcept {
  if (st.have_camera) {
    if (uptr cs = resolve_camera_state(env))
      (void)env.mem->write_bytes(cs + kCameraBegin, st.camera);
  }
  if (st.have_component) {
    if (uptr comp = resolve_camera_component(env)) {
      if (env.mem->is_mapped(comp + kCameraTurnOff, kCameraTurnBytes, platform::MemPerm::ReadWrite))
        (void)env.mem->write_bytes(comp + kCameraTurnOff, st.comp_turn);
    }
  }
  if (env.build->player_camera_snap) {
    if (uptr comp = resolve_camera_component(env))
      game::call_game<void(uptr)>(env.main_base, env.build->player_camera_snap, comp);
  }
}

bool camera_angle_exceeded(const MemfileSlot& st) noexcept {
  auto pose = game::CameraSteer::read_pose();
  if (!pose.has_value())
    return false;
  const f32 sx = st.view[3] - st.view[0];
  const f32 sz = st.view[5] - st.view[2];
  const f32 cx = static_cast<f32>(pose->at[0] - pose->eye[0]);
  const f32 cz = static_cast<f32>(pose->at[2] - pose->eye[2]);
  const f32 sl = __builtin_sqrtf(sx * sx + sz * sz);
  const f32 cl = __builtin_sqrtf(cx * cx + cz * cz);
  if (sl < 0.01f || cl < 0.01f)
    return false;
  f32 dot = (sx * cx + sz * cz) / (sl * cl);
  if (dot > 1.0f)
    dot = 1.0f;
  if (dot < -1.0f)
    dot = -1.0f;
  const f32 cos_thresh = std::cos(kCameraTurnedDeg * 3.14159265f / 180.0f);
  return dot < cos_thresh;
}

void restore_vitals_and_clock(const MemfileSlot& st) noexcept {
  if (st.have_life) {
    if (auto hp = game::link_health(); hp.has_value())
      (void)hp->cur.write(st.life);
  }
  if (st.have_magic) {
    if (auto gd = game::active_gamedata(); gd.has_value())
      (void)gd->set_int(kFieldMagic, st.magic);
  }
  if (st.have_time)
    timeofday_feature().set_seconds(st.time_sec);
}

void place_link_from_slot(const MemfileSlot& st) noexcept {
  if (!st.have_pos)
    return;
  const Vec3 target{static_cast<f32>(st.x), static_cast<f32>(st.y), static_cast<f32>(st.z)};
  if (auto cct = game::link_cct(); cct.has_value()) {
    (void)game::cct_set_position(*cct, target);
  }
}

bool ascii_less(std::string_view a, std::string_view b) noexcept {
  const usize n = a.size() < b.size() ? a.size() : b.size();
  for (usize i = 0; i < n; ++i) {
    char ca = a[i];
    char cb = b[i];
    if (ca >= 'A' && ca <= 'Z')
      ca = static_cast<char>(ca + ('a' - 'A'));
    if (cb >= 'A' && cb <= 'Z')
      cb = static_cast<char>(cb + ('a' - 'A'));
    if (ca != cb)
      return ca < cb;
  }
  return a.size() < b.size();
}

bool valid_item_name(std::string_view name) noexcept {
  if (name.empty() || name.size() > kMemfileNameMax)
    return false;
  if (name == "." || name == "..")
    return false;
  for (char c : name) {
    if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
        c == '>' || c == '|') {
      return false;
    }
  }
  return true;
}

std::string_view active_game_version() noexcept {
  const auto env = game::active_env();
  return (env.valid() && env.build) ? env.build->version : std::string_view{"1.0.0"};
}

}  // namespace

MemfileFeature& memfile_feature() noexcept { return g_memfile; }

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
  slots_[idx].clear();
}

void MemfileFeature::format_slot_text(usize idx, StringSink& out) const noexcept {
  if (idx >= kMemfileSlots)
    return;
  out.append("slot ");
  out.append_int(static_cast<i64>(idx + 1));
  out.append(": ");
  const auto& s = slots_[idx];
  if (!s.occupied) {
    out.append("(empty)");
    return;
  }
  out.append(s.map.view());
  if (s.child == 1)
    out.append(" (C)");
  else if (s.child == 0)
    out.append(" (A)");
}

bool MemfileFeature::save_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  if (!std::holds_alternative<Idle>(state_)) {
    render::post_notice("memfile is busy");
    return false;
  }
  const auto env = game::active_env();
  auto gd = game::active_gamedata();
  if (!env.valid() || !gd.has_value()) {
    render::post_notice("can't save memfile: game data not found");
    return false;
  }

  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value() || map->empty()) {
    render::post_notice("can't save memfile: not in a map");
    return false;
  }

  staging_slot_.clear();
  auto& s = staging_slot_;
  s.occupied = true;
  s.map = *map;
  if (auto start = gd->get_str(kFieldStartPos); start.has_value())
    s.start = *start;

  if (auto p = game::link_drawn_pos(); p.has_value()) {
    s.x = p->x;
    s.y = p->y;
    s.z = p->z;
    s.have_pos = true;
  }
  if (auto f = game::link_facing(); f.has_value()) {
    s.fx = f->fx;
    s.fz = f->fz;
  }
  if (auto hp = game::link_health(); hp.has_value()) {
    if (auto cur = hp->cur.read(); cur.has_value()) {
      s.life = *cur;
      s.have_life = true;
    }
  }
  if (auto mp = gd->get_int(kFieldMagic); mp.has_value()) {
    s.magic = *mp;
    s.have_magic = true;
  }
  if (auto t = timeofday_feature().get_seconds(); t.has_value()) {
    s.time_sec = *t;
    s.have_time = true;
  }
  if (auto child = gd->get_bool(game::field::kIsChildhood); child.has_value())
    s.child = *child ? 1 : 0;

  if (session_)
    capture_session_fields(s, pool_);
  capture_link_extra(env, s);
  capture_camera_state(env, s);
  if (actors_) {
    (void)capture_actors_and_cuccos(s, pool_);
    (void)capture_held_actor(s, pool_);
  }

  // Kick GameDataMgr binary serializer into a RAII PoolBuf.
  uptr mgr = 0;
  u32 buf_size = 0;
  if (env.build->gd_request_save && gd_file0_desc(env, mgr, buf_size)) {
    world_hook(env, env.build->wm_on_save);
    auto staging = MemfileBuf::alloc(pool_, buf_size);
    if (staging && game::call_game<bool(void*, void*, int)>(
                       env.main_base, env.build->gd_request_save, reinterpret_cast<void*>(mgr),
                       staging.data(), 0)) {
      saving_staging_ = std::move(staging);
      SavingGd sg{};
      sg.slot_idx = idx;
      sg.timeout.start(kSaveWaitTimeout);
      state_ = sg;
      set_status("saving...");
      return true;
    }
  }

  // Direct commit when GameDataMgr async save is unavailable (e.g., host test).
  slots_[idx] = std::move(staging_slot_);
  staging_slot_.clear();
  set_status("saved");
  render::post_noticef("memfile %u saved", static_cast<unsigned>(idx + 1));
  return true;
}

void MemfileFeature::start_gd_load(usize idx, bool fast) noexcept {
  const auto env = game::active_env();
  const auto& s = slots_[idx];
  uptr mgr = 0;
  u32 buf_size = 0;
  if (env.valid() && s.save_buf && !s.save_buf.empty() && env.build->gd_request_load &&
      gd_file0_desc(env, mgr, buf_size)) {
    if (game::call_game<bool(void*, const void*, int)>(
            env.main_base, env.build->gd_request_load, reinterpret_cast<void*>(mgr),
            s.save_buf.data(), 0)) {
      LoadingGd lg{};
      lg.slot_idx = idx;
      lg.fast_reload = fast;
      lg.timeout.start(kGdLoadTimeout);
      state_ = lg;
      return;
    }
  }

  // Direct fallback without GD binary blob.
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (fast) {
      if (env.valid())
        reset_preactor_flags(env);
      (void)gd->set_bool(kFieldReqResetGimmick, true);
      FastWaitReset fw{};
      fw.slot_idx = idx;
      fw.timeout.start(kResetTimeout);
      state_ = fw;
    } else {
      if (s.child == 0 || s.child == 1)
        (void)gd->set_bool(game::field::kIsChildhood, s.child == 1);
      (void)gd->set_bool(kFieldAlreadyResetLoad, true);
      if (s.have_pos) {
        (void)gd->set_bool(kFieldOverrideTraverse, true);
        (void)gd->set_vec3(kFieldOverrideTraversePos,
                           Vec3{static_cast<f32>(s.x), static_cast<f32>(s.y), static_cast<f32>(s.z)});
      }
      const std::string_view start_pt = s.start.empty() ? std::string_view{"StartPos_Default"}
                                                        : s.start.view();
      warp_feature().start_warp(s.map.view(), start_pt, false, {}, true);
      WaitLoading wl{};
      wl.slot_idx = idx;
      wl.old_actor = game::link_actor();
      wl.timeout.start(kArrivalTimeout);
      state_ = wl;
    }
  } else {
    state_ = Idle{};
  }
}

bool MemfileFeature::load_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  if (!slots_[idx].occupied) {
    render::post_notice("that memfile is empty");
    return false;
  }
  if (!std::holds_alternative<Idle>(state_) && !std::holds_alternative<CameraGuard>(state_)) {
    render::post_notice("memfile is busy");
    return false;
  }
  state_ = Idle{};
  cancel_held_restore();

  const auto& s = slots_[idx];
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return false;

  const auto cur_map = gd->get_str(game::field::kCurrentMap);
  const i32 cur_child = gd->get_bool(game::field::kIsChildhood).value_or(true) ? 1 : 0;
  const bool same_map_age = cur_map.has_value() && *cur_map == s.map.view() &&
                            (s.child < 0 || cur_child == s.child);
  const bool fast = fast_reload_ && same_map_age;

  set_status(fast ? "loading (fast)..." : "loading...");

  // If a cutscene/event is active, cancel it first.
  if (!eventskip_feature().flow_name().empty()) {
    eventskip_feature().end_now();
    CancelEvent ce{};
    ce.slot_idx = idx;
    ce.fast_reload = fast;
    ce.timeout.start(kEventCancelTimeout);
    state_ = ce;
    return true;
  }

  start_gd_load(idx, fast);
  return true;
}

void MemfileFeature::begin_post_load(usize idx, bool fast) noexcept {
  const auto env = game::active_env();
  const auto& s = slots_[idx];

  if (session_)
    restore_session_fields(s);
  restore_vitals_and_clock(s);
  place_link_from_slot(s);
  if (env.valid())
    restore_link_extra(env, s);

  if (actors_ && s.have_actors) {
    RestoreActors ra{};
    ra.slot_idx = idx;
    ra.fast_reload = fast;
    ra.pass = 0;
    state_ = ra;
  } else if (actors_ && s.held.valid) {
    begin_held_restore(s);
    state_ = RestoreHeld{idx, fast};
  } else if (s.have_camera) {
    RestoreCamera rc{};
    rc.slot_idx = idx;
    rc.fast_reload = fast;
    rc.timeout.start(kCameraSettleMax);
    state_ = rc;
  } else {
    set_status("loaded");
    render::post_noticef("memfile %u loaded", static_cast<unsigned>(idx + 1));
    state_ = Idle{};
  }
}

void MemfileFeature::finish_camera_restore(usize idx, bool fast) noexcept {
  set_status("loaded");
  render::post_noticef("memfile %u loaded", static_cast<unsigned>(idx + 1));
  if (!fast && slots_[idx].have_camera) {
    CameraGuard cg{};
    cg.slot_idx = idx;
    cg.frames_left = kCameraGuardFrames;
    cg.reapplies = 0;
    state_ = cg;
  } else {
    state_ = Idle{};
  }
}

void MemfileFeature::on_frame(bool menu_open) noexcept {
  // Process slot hotkeys when menu is closed.
  if (!menu_open) {
    auto& binds = app::binds();
    if (binds.triggered(app::Command::MemfileNext)) {
      active_slot_ = (active_slot_ + 1) % kMemfileSlots;
      std::array<char, 64> sbuf{};
      StringSink ss(sbuf);
      format_slot_text(active_slot_, ss);
      render::post_noticef("memfile %s", ss.view().data());
    } else if (binds.triggered(app::Command::MemfilePrev)) {
      active_slot_ = (active_slot_ + kMemfileSlots - 1) % kMemfileSlots;
      std::array<char, 64> sbuf{};
      StringSink ss(sbuf);
      format_slot_text(active_slot_, ss);
      render::post_noticef("memfile %s", ss.view().data());
    } else if (binds.triggered(app::Command::MemfileSave)) {
      (void)save_slot(active_slot_);
    } else if (binds.triggered(app::Command::MemfileLoad)) {
      (void)load_slot(active_slot_);
    }
  }

  const auto env = game::active_env();

  // Advance state machine cleanly via std::visit.
  enum class NextAction : u8 { None, GoIdle, StartGdLoad, BeginPostLoad, FinishCam };
  NextAction next = NextAction::None;
  usize next_idx = 0;
  bool next_fast = false;

  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](SavingGd& sg) {
            uptr mgr = 0;
            u32 buf_size = 0;
            const uptr desc0 = env.valid() ? gd_file0_desc(env, mgr, buf_size) : 0;
            const u8 flags =
                (desc0 && env.valid()) ? env.mem->read<u8>(desc0 + kGdDescFlags).value_or(0) : 0;
            if (desc0 && (flags & kGdFlagSaveWork) == 0) {
              const u32 written = env.mem->read<u32>(desc0 + kGdDescWritten).value_or(0);
              const usize final_sz = (written > 0 && written <= saving_staging_.size())
                                         ? written
                                         : saving_staging_.size();
              saving_staging_.shrink(final_sz);
              staging_slot_.save_buf = std::move(saving_staging_);
              slots_[sg.slot_idx] = std::move(staging_slot_);
              staging_slot_.clear();
              set_status("saved");
              render::post_noticef("memfile %u saved", static_cast<unsigned>(sg.slot_idx + 1));
              next = NextAction::GoIdle;
              return;
            }
            if (sg.timeout.tick()) {
              saving_staging_.reset();
              staging_slot_.clear();
              set_status("save timed out");
              render::post_notice("memfile save timed out");
              next = NextAction::GoIdle;
            }
          },
          [&](CancelEvent& ce) {
            if (eventskip_feature().flow_name().empty() || ce.timeout.tick()) {
              next = NextAction::StartGdLoad;
              next_idx = ce.slot_idx;
              next_fast = ce.fast_reload;
            }
          },
          [&](LoadingGd& lg) {
            if (!lg.timeout.tick() && lg.timeout.remaining > kGdLoadTimeout - 5u)
              return;
            if (env.valid()) {
              world_hook(env, env.build->wm_on_load);
              navi_on_load(env);
              resync_scene_gd_component(env, kSceneTimer, env.build->vt_timer_mgr);
              resync_scene_gd_component(env, kSceneMinigame, env.build->vt_minigame_mgr);
            }
            (void)quests_feature().sync_on_load();

            const auto& s = slots_[lg.slot_idx];
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (lg.fast_reload) {
                if (env.valid()) {
                  reset_preactor_flags(env);
                  refresh_warp_mgr(env);
                }
                (void)gd->set_bool(kFieldReqResetGimmick, true);
                FastWaitReset fw{};
                fw.slot_idx = lg.slot_idx;
                fw.timeout.start(kResetTimeout);
                state_ = fw;
                return;
              }
              if (s.child == 0 || s.child == 1)
                (void)gd->set_bool(game::field::kIsChildhood, s.child == 1);
              (void)gd->set_bool(kFieldAlreadyResetLoad, true);
              if (s.have_pos) {
                (void)gd->set_bool(kFieldOverrideTraverse, true);
                (void)gd->set_vec3(
                    kFieldOverrideTraversePos,
                    Vec3{static_cast<f32>(s.x), static_cast<f32>(s.y), static_cast<f32>(s.z)});
              }
              const std::string_view start_pt =
                  s.start.empty() ? std::string_view{"StartPos_Default"} : s.start.view();
              warp_feature().start_warp(s.map.view(), start_pt, false, {}, true);
              WaitLoading wl{};
              wl.slot_idx = lg.slot_idx;
              wl.old_actor = game::link_actor();
              wl.timeout.start(kArrivalTimeout);
              state_ = wl;
              return;
            }
            next = NextAction::GoIdle;
          },
          [&](FastWaitReset& fw) {
            auto gd = game::active_gamedata();
            const bool req = gd ? gd->get_bool(kFieldReqResetGimmick).value_or(false) : false;
            if (req)
              fw.saw_req = true;
            if (!gd || !gd->game_paused())
              ++fw.unpaused_frames;
            if ((fw.saw_req && !req) || fw.unpaused_frames >= 12u || fw.timeout.tick()) {
              next = NextAction::BeginPostLoad;
              next_idx = fw.slot_idx;
              next_fast = true;
            }
          },
          [&](WaitLoading& wl) {
            auto gd = game::active_gamedata();
            const bool loading_banc =
                gd ? gd->get_bool(kFieldIsLoadingBanc).value_or(false) : false;
            const uptr cur_link = game::link_actor();
            if (loading_banc || (wl.old_actor && cur_link != wl.old_actor))
              wl.saw_unload = true;
            if (wl.saw_unload && !loading_banc && cur_link != 0) {
              if (++wl.quiet_frames >= kQuietFrames) {
                if (gd)
                  (void)gd->set_bool(kFieldOverrideTraverse, false);
                next = NextAction::BeginPostLoad;
                next_idx = wl.slot_idx;
                next_fast = false;
                return;
              }
            } else {
              wl.quiet_frames = 0;
            }
            if (wl.timeout.tick()) {
              if (gd)
                (void)gd->set_bool(kFieldOverrideTraverse, false);
              next = NextAction::BeginPostLoad;
              next_idx = wl.slot_idx;
              next_fast = false;
            }
          },
          [&](RestoreActors& ra) {
            const bool first = (ra.pass == 0);
            const bool last = (ra.pass + 1 >= kActorRestorePasses);
            restore_actors_pass(slots_[ra.slot_idx], first, last);
            place_link_from_slot(slots_[ra.slot_idx]);
            ++ra.pass;
            if (last) {
              const usize idx = ra.slot_idx;
              const bool fast = ra.fast_reload;
              if (slots_[idx].held.valid) {
                begin_held_restore(slots_[idx]);
                state_ = RestoreHeld{idx, fast};
              } else if (slots_[idx].have_camera) {
                RestoreCamera rc{};
                rc.slot_idx = idx;
                rc.fast_reload = fast;
                rc.timeout.start(kCameraSettleMax);
                state_ = rc;
              } else {
                set_status("loaded");
                render::post_noticef("memfile %u loaded", static_cast<unsigned>(idx + 1));
                next = NextAction::GoIdle;
              }
            }
          },
          [&](RestoreHeld& rh) {
            if (!step_held_restore(slots_[rh.slot_idx])) {
              const usize idx = rh.slot_idx;
              const bool fast = rh.fast_reload;
              if (slots_[idx].have_camera) {
                RestoreCamera rc{};
                rc.slot_idx = idx;
                rc.fast_reload = fast;
                rc.timeout.start(kCameraSettleMax);
                state_ = rc;
              } else {
                set_status("loaded");
                render::post_noticef("memfile %u loaded", static_cast<unsigned>(idx + 1));
                next = NextAction::GoIdle;
              }
            }
          },
          [&](RestoreCamera& rc) {
            const auto& s = slots_[rc.slot_idx];
            if (env.valid())
              apply_camera_state(env, s);
            ++rc.frames;
            bool settled = false;
            if (rc.frames >= kCameraWriteFrames) {
              if (auto pose = game::CameraSteer::read_pose(); pose.has_value()) {
                const f32 ax = static_cast<f32>(pose->at[0]);
                const f32 ay = static_cast<f32>(pose->at[1]);
                const f32 az = static_cast<f32>(pose->at[2]);
                const f32 gap = std::max({std::fabs(ax - s.view[3]),
                                          std::fabs(ay - s.view[4]),
                                          std::fabs(az - s.view[5])});
                const f32 moved = std::max({std::fabs(ax - rc.last_at[0]),
                                            std::fabs(ay - rc.last_at[1]),
                                            std::fabs(az - rc.last_at[2])});
                rc.last_at = {ax, ay, az};
                if (gap <= kCameraNear || moved <= kCameraStill)
                  settled = true;
              } else {
                settled = true;
              }
            }
            if (settled || rc.timeout.tick()) {
              next = NextAction::FinishCam;
              next_idx = rc.slot_idx;
              next_fast = rc.fast_reload;
            }
          },
          [&](CameraGuard& cg) {
            if (cg.frames_left == 0) {
              next = NextAction::GoIdle;
              return;
            }
            --cg.frames_left;
            if (cg.reapplies < kCameraGuardReapplies && camera_angle_exceeded(slots_[cg.slot_idx])) {
              if (env.valid())
                apply_camera_state(env, slots_[cg.slot_idx]);
              ++cg.reapplies;
            }
          },
      },
      state_);

  switch (next) {
    case NextAction::None:
      break;
    case NextAction::GoIdle:
      state_ = Idle{};
      break;
    case NextAction::StartGdLoad:
      start_gd_load(next_idx, next_fast);
      break;
    case NextAction::BeginPostLoad:
      begin_post_load(next_idx, next_fast);
      break;
    case NextAction::FinishCam:
      finish_camera_restore(next_idx, next_fast);
      break;
  }
}

// --- SD card export/import & folder browser ----------------------------------------------------

void MemfileFeature::build_sd_path(FixedString<256>& out, std::string_view name,
                                   std::string_view ext) const noexcept {
  out.clear();
  out.append(kSzmDir);
  if (!browsing_.empty()) {
    out.push_back('/');
    out.append(browsing_.view());
  }
  if (!name.empty()) {
    out.push_back('/');
    out.append(name);
    out.append(ext);
  }
}

bool MemfileFeature::export_slot(usize idx, platform::IFileSystem& fs, std::string_view path,
                                 std::string_view name) noexcept {
  if (idx >= kMemfileSlots || !slots_[idx].occupied) {
    render::post_notice("that memfile is empty");
    return false;
  }
  auto buf = encode_szm_alloc(slots_[idx], name, active_game_version(), PACKAGE_VERSION, pool_);
  if (!buf) {
    set_status(szm_error_message(buf.error()));
    render::post_notice(szm_error_message(buf.error()));
    return false;
  }
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir(kSzmDir);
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
  auto fh = fs.open_file(path, platform::OpenMode::Read);
  if (!fh.has_value()) {
    set_status("couldn't read memfile");
    render::post_notice("couldn't open that memfile");
    return false;
  }
  i64 fsz = 0;
  {
    platform::ScopedFile guard(fs, *fh);
    auto fsize = fs.file_size(guard.handle());
    if (!fsize.has_value() || *fsize <= 0 || *fsize > static_cast<i64>(kGdMaxSaveBuf + (1u << 20))) {
      set_status("couldn't read memfile");
      render::post_notice("couldn't read that memfile");
      return false;
    }
    fsz = *fsize;
  }
  auto buf = MemfileBuf::alloc(pool_, static_cast<usize>(fsz));
  if (!buf) {
    set_status(szm_error_message(SzmError::OutOfMemory));
    render::post_notice(szm_error_message(SzmError::OutOfMemory));
    return false;
  }
  auto n = fs.read_file(path, buf.span());
  if (!n.has_value()) {
    set_status("couldn't read memfile");
    render::post_notice("couldn't read that memfile");
    return false;
  }
  MemfileSlot loaded{};
  auto res = decode_szm({buf.data(), *n}, loaded, active_game_version(), pool_);
  if (!res.has_value() && res.error() == SzmError::OutOfMemory && slots_[idx].occupied) {
    slots_[idx].clear();
    res = decode_szm({buf.data(), *n}, loaded, active_game_version(), pool_);
  }
  if (!res.has_value()) {
    set_status(szm_error_message(res.error()));
    render::post_notice(szm_error_message(res.error()));
    return false;
  }
  slots_[idx] = std::move(loaded);
  set_status("imported");
  return true;
}

i32 MemfileFeature::list_files(platform::IFileSystem& fs) noexcept {
  file_count_ = 0;
  folder_count_ = 0;
  FixedString<256> dir{};
  build_sd_path(dir, {}, {});
  auto dh = fs.open_dir(dir.view(), platform::OpenDirMode::All);
  if (!dh.has_value())
    return 0;
  platform::ScopedDir guard(fs, *dh);

  std::array<FixedString<kMemfileNameMax + 1>, kMemfileFilesMax> dirs{};
  std::array<FixedString<kMemfileNameMax + 1>, kMemfileFilesMax> files{};
  i32 ndirs = 0;
  i32 nfiles = 0;

  std::array<platform::DirEntry, 16> batch{};
  while (true) {
    auto got = fs.read_dir(guard.handle(), batch);
    if (!got.has_value() || *got == 0)
      break;
    for (usize i = 0; i < *got; ++i) {
      const auto sv = batch[i].name_view();
      if (batch[i].type == platform::DirEntryType::Directory) {
        if (valid_item_name(sv) && ndirs < static_cast<i32>(kMemfileFilesMax))
          dirs[ndirs++].assign(sv);
      } else {
        if (sv.size() > kSzmExt.size() && sv.substr(sv.size() - kSzmExt.size()) == kSzmExt) {
          const auto stem = sv.substr(0, sv.size() - kSzmExt.size());
          if (valid_item_name(stem) && nfiles < static_cast<i32>(kMemfileFilesMax))
            files[nfiles++].assign(stem);
        }
      }
    }
  }

  std::sort(dirs.begin(), dirs.begin() + ndirs,
            [](const auto& a, const auto& b) { return ascii_less(a.view(), b.view()); });
  std::sort(files.begin(), files.begin() + nfiles,
            [](const auto& a, const auto& b) { return ascii_less(a.view(), b.view()); });

  for (i32 i = 0; i < ndirs && file_count_ < static_cast<i32>(kMemfileFilesMax); ++i)
    file_names_[file_count_++] = dirs[i];
  folder_count_ = file_count_;
  for (i32 i = 0; i < nfiles && file_count_ < static_cast<i32>(kMemfileFilesMax); ++i)
    file_names_[file_count_++] = files[i];
  return file_count_;
}

std::string_view MemfileFeature::file_name(i32 i) const noexcept {
  if (i < 0 || i >= file_count_)
    return {};
  return file_names_[i].view();
}

bool MemfileFeature::browse_into(i32 i, platform::IFileSystem& fs) noexcept {
  if (i < 0 || i >= folder_count_)
    return false;
  const auto sub = file_names_[i].view();
  const usize need = browsing_.size() + (browsing_.empty() ? 0 : 1) + sub.size();
  if (need >= kMemfileFolderLen)
    return false;
  if (!browsing_.empty())
    browsing_.push_back('/');
  browsing_.append(sub);
  (void)list_files(fs);
  return true;
}

void MemfileFeature::browse_up(platform::IFileSystem& fs) noexcept {
  if (browsing_.empty())
    return;
  const auto sv = browsing_.view();
  usize slash = sv.size();
  for (usize i = sv.size(); i > 0; --i) {
    if (sv[i - 1] == '/') {
      slash = i - 1;
      break;
    }
  }
  if (slash < sv.size())
    browsing_.assign(sv.substr(0, slash));
  else
    browsing_.clear();
  (void)list_files(fs);
}

void MemfileFeature::browse_top(platform::IFileSystem& fs) noexcept {
  browsing_.clear();
  (void)list_files(fs);
}

bool MemfileFeature::make_folder(std::string_view name, platform::IFileSystem& fs) noexcept {
  if (!valid_item_name(name)) {
    render::post_notice("no name: no folder made");
    return false;
  }
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir(kSzmDir);
  FixedString<256> path{};
  build_sd_path(path, name, {});
  if (!fs.create_dir(path.view()).has_value()) {
    render::post_notice("folder not made (see the log)");
    return false;
  }
  (void)list_files(fs);
  FixedString<48> nbuf{};
  nbuf.assign(name);
  render::post_noticef("folder made: %s", nbuf.c_str());
  return true;
}

bool MemfileFeature::delete_folder(platform::IFileSystem& fs) noexcept {
  if (browsing_.empty()) {
    render::post_notice("the top folder can't be deleted");
    return false;
  }
  FixedString<256> path{};
  build_sd_path(path, {}, {});
  if (!fs.delete_tree(path.view()).has_value()) {
    render::post_notice("folder not deleted (see the log)");
    return false;
  }
  browse_up(fs);
  render::post_notice("folder deleted");
  return true;
}

bool MemfileFeature::export_named(usize idx, std::string_view name,
                                  platform::IFileSystem& fs) noexcept {
  if (!valid_item_name(name)) {
    render::post_notice("a memfile needs a name to export");
    return false;
  }
  FixedString<256> path{};
  build_sd_path(path, name, kSzmExt);
  return export_slot(idx, fs, path.view(), name);
}

bool MemfileFeature::import_listed(i32 i, usize idx, platform::IFileSystem& fs) noexcept {
  if (i < folder_count_ || i >= file_count_)
    return false;
  FixedString<256> path{};
  build_sd_path(path, file_names_[i].view(), kSzmExt);
  const bool ok = import_slot(idx, fs, path.view());
  if (ok) {
    render::post_noticef("%s imported to memfile %u", file_names_[i].c_str(),
                         static_cast<unsigned>(idx + 1));
  }
  return ok;
}

bool MemfileFeature::delete_listed(i32 i, platform::IFileSystem& fs) noexcept {
  if (i < folder_count_ || i >= file_count_)
    return false;
  FixedString<48> deleted_name{};
  deleted_name.assign(file_names_[i].view());
  FixedString<256> path{};
  build_sd_path(path, file_names_[i].view(), kSzmExt);
  if (!fs.delete_file(path.view()).has_value()) {
    render::post_notice("memfile not deleted (see the log)");
    return false;
  }
  (void)list_files(fs);
  render::post_noticef("deleted %s", deleted_name.c_str());
  return true;
}

// --- Settings, Menu & Remote -------------------------------------------------------------------

void MemfileFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("memfile_fast_reload", fast_reload_);
  s.visit("memfile_session", session_);
  s.visit("memfile_actors", actors_);
}

void MemfileFeature::rebuild_delete_page() noexcept {
  if (delete_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(delete_page_id_);
  if (!page)
    return;
  page->items.clear();

  static FixedString<96> s_del_title{};
  s_del_title.clear();
  s_del_title.append("delete memfiles");
  if (!browsing_.empty()) {
    s_del_title.append("/");
    s_del_title.append(browsing_.view());
  }
  static FixedString<96> s_del_counts{};
  s_del_counts.clear();
  const i32 n_files = file_count_ - folder_count_;
  s_del_counts.append("and everything in it: ");
  s_del_counts.append_int(n_files);
  s_del_counts.append(n_files == 1 ? " memfile, " : " memfiles, ");
  s_del_counts.append_int(folder_count_);
  s_del_counts.append(folder_count_ == 1 ? " folder" : " folders");

  app::MenuBuilder b(ms, delete_page_id_);
  b.label(s_del_title.view(), true)
      .label(s_del_counts.view(), true)
      .label("this can't be undone", false)
      .end_group()
      .action("no",
              [this]() noexcept {
                render::post_notice("folder kept");
                app::menu_system().goto_page(browser_page_id_);
              })
      .hint("keep this folder and go back")
      .action("yes, delete folder",
              [this]() noexcept {
                (void)delete_folder(platform::sd_fs());
                rebuild_browser_page();
                app::menu_system().goto_page(browser_page_id_);
              })
      .hint("permanently delete this folder and everything in it");
  page->cursor = 3;  // default to "no"
  ms.refresh_page(delete_page_id_);
}

void MemfileFeature::rebuild_browser_page() noexcept {
  if (browser_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(browser_page_id_);
  if (!page)
    return;
  const usize saved_cursor = page->cursor;
  page->items.clear();
  armed_import_ = -1;
  armed_delete_ = -1;
  file_part_idx_ = -1;
  file_part_ = 0;

  auto& fs = platform::sd_fs();
  (void)list_files(fs);

  const bool top = browsing_.empty();
  static FixedString<96> s_path_label{};
  s_path_label.clear();
  s_path_label.append("memfiles");
  if (!top) {
    s_path_label.append("/");
    s_path_label.append(browsing_.view());
  }

  static FixedString<96> s_slot_line{};
  s_slot_line.clear();
  s_slot_line.append("slot ");
  s_slot_line.append_int(static_cast<i64>(active_slot_ + 1));
  s_slot_line.append(": select a file to import, export here writes it");

  static FixedString<48> s_cur_folder{};
  s_cur_folder.clear();
  if (top) {
    s_cur_folder.append("memfiles");
  } else {
    const auto sv = browsing_.view();
    usize last_slash = sv.size();
    for (usize i = sv.size(); i > 0; --i) {
      if (sv[i - 1] == '/') {
        last_slash = i - 1;
        break;
      }
    }
    s_cur_folder.append(
        last_slash + 1u < sv.size()
            ? std::string_view(sv.data() + last_slash + 1u, sv.size() - last_slash - 1u)
            : sv);
  }

  app::MenuBuilder b(ms, browser_page_id_);
  b.label(s_path_label.view(), true);
  b.action("new folder", [this]() noexcept {
    app::ui::open_text_input("folder name", "", kMemfileNameMax,
                             app::core_settings().system_keyboard, [this]() noexcept {
      const auto txt = app::ui::osk().text();
      if (!txt.empty()) {
        (void)make_folder(txt, platform::sd_fs());
        rebuild_browser_page();
      }
    });
  }).gfx_icon(render::gfx_icon::kFolderAdd)
      .hint("new folder: {bind_select} names a folder, made in this one");

  b.action("export here", [this]() noexcept {
    if (!slots_[active_slot_].occupied) {
      render::post_notice("that memfile is empty");
      return;
    }
    const std::string_view def = slots_[active_slot_].map.view();
    app::ui::open_text_input(
        "memfile name", def, kMemfileNameMax, app::core_settings().system_keyboard,
        [this]() noexcept {
          const auto txt = app::ui::osk().text();
          if (!txt.empty()) {
            (void)export_named(active_slot_, txt, platform::sd_fs());
            rebuild_browser_page();
          }
        });
  }).gfx_icon(render::gfx_icon::kSaveAdd)
      .hint("export here: {bind_select} names the selected slot's memfile, then writes it into this folder");

  if (!top && delete_page_id_ != 0xFFFFu) {
    b.action("delete this folder", [this]() noexcept {
      rebuild_delete_page();
      app::menu_system().goto_page(delete_page_id_);
    }).gfx_icon(render::gfx_icon::kFolderRemove)
        .hint("delete this folder: asks first, then deletes it and every memfile and folder in it");
  }

  b.label(s_slot_line.view(), true);
  b.heading("files").end_group();

  // Current folder's own row (at top: memfiles; in subfolder: up a folder).
  b.action(s_cur_folder.view(), [this]() noexcept {
    if (browsing_.empty())
      return;
    browse_up(platform::sd_fs());
    rebuild_browser_page();
  }).gfx_icon(top ? render::gfx_icon::kFolder : render::gfx_icon::kFolderUp)
      .hint(top ? "sloperinaGZ/memfiles: the top folder"
                : "{bind_select}: up a folder, to the one this is in");

  for (i32 i = 0; i < folder_count_; ++i) {
    b.action(file_names_[i].view(), [this, i]() noexcept {
      if (browse_into(i, platform::sd_fs()))
        rebuild_browser_page();
    }).indent(1)
        .gfx_icon(render::gfx_icon::kFolder)
        .hint("{bind_select}: open this folder");
  }

  for (i32 i = folder_count_; i < file_count_; ++i) {
    b.dynamic_value(
         file_names_[i].view(),
         [](void* ctx, StringSink& out) noexcept {
           const i32 idx = static_cast<i32>(reinterpret_cast<intptr_t>(ctx));
           if (g_memfile.armed_delete_ == idx) {
             out.append("press again: delete");
           } else if (g_memfile.armed_import_ == idx) {
             out.append("press again: replace");
           } else if (g_memfile.file_part_idx_ == idx && g_memfile.file_part_ == 1) {
             out.append("[delete]");
           } else {
             out.append("import");
           }
         },
         reinterpret_cast<void*>(static_cast<intptr_t>(i)), true,
         [this, i]() noexcept {
           const bool del_mode = (file_part_idx_ == i && file_part_ == 1);
           if (del_mode) {
             armed_import_ = -1;
             if (armed_delete_ != i) {
               armed_delete_ = i;
               return;
             }
             armed_delete_ = -1;
             if (delete_listed(i, platform::sd_fs()))
               rebuild_browser_page();
             return;
           }
           armed_delete_ = -1;
           if (slots_[active_slot_].occupied && armed_import_ != i) {
             armed_import_ = i;
             return;
           }
           armed_import_ = -1;
           if (import_listed(i, active_slot_, platform::sd_fs()))
             app::menu_system().goto_page(slot_page_id_);
         })
        .indent(1)
        .gfx_icon(render::gfx_icon::kSave)
        .hint("{bind_select}: import or delete   d-left/right: switch import / delete");
    if (auto* p = ms.page(browser_page_id_); p && !p->items.empty()) {
      if (auto* dv = std::get_if<app::DynamicValueData>(&p->items.back().data)) {
        dv->on_change = [](int delta, void* ctx) noexcept {
          const i32 idx = static_cast<i32>(reinterpret_cast<intptr_t>(ctx));
          if (g_memfile.file_part_idx_ != idx) {
            g_memfile.file_part_idx_ = idx;
            g_memfile.file_part_ = delta > 0 ? 1 : 0;
          } else {
            g_memfile.file_part_ = (g_memfile.file_part_ == 0) ? 1 : 0;
          }
          g_memfile.armed_import_ = -1;
          g_memfile.armed_delete_ = -1;
        };
      }
    }
  }

  if (file_count_ == 0) {
    b.label("(empty)", false).indent(1);
  }

  b.end_group().back("return");
  ms.refresh_page(browser_page_id_);
  if (!page->items.empty())
    page->cursor = saved_cursor < page->items.size() ? saved_cursor : (page->items.size() - 1);
}

void MemfileFeature::on_menu(app::MenuBuilder& root) noexcept {
  static constinit i32 slot_idx = 0;
  static constexpr std::array<std::string_view, 5> kSlotChoiceLabels = {"1", "2", "3", "4", "5"};
  static constexpr std::array<std::string_view, 5> kSlotRowLabels = {
      "slot 1", "slot 2", "slot 3", "slot 4", "slot 5"};

  root.submenu("save / memfile management", [this](app::MenuBuilder& sm) {
    sm.submenu("memfiles", [this](app::MenuBuilder& m) {
      slot_page_id_ = m.page_id();
      m.choice("slot", slot_idx, kSlotChoiceLabels,
               [this]() noexcept { active_slot_ = static_cast<usize>(slot_idx); })
          .hint("select memfile slot 1-5")
          .action("save memfile", [this]() noexcept { (void)save_slot(active_slot_); })
          .hint("{bind_mem_save}: save current state into the selected slot")
          .action("load memfile", [this]() noexcept { (void)load_slot(active_slot_); })
          .hint("{bind_mem_load}: restore state from the selected slot")
          .submenu("import/export",
                   [this](app::MenuBuilder& fm) {
                     browser_page_id_ = fm.page_id();
                     delete_page_id_ = app::menu_system().create_page("delete folder");
                     if (auto* p = app::menu_system().page(browser_page_id_)) {
                       p->on_enter = [this]() noexcept { rebuild_browser_page(); };
                     }
                   })
          .gfx_icon(render::gfx_icon::kFolder)
          .hint("import or export .szm memfiles on the SD card")
          .toggle("fast same-map", fast_reload_)
          .hint("skip full reload when loading a memfile on the same map")
          .toggle("session flags", session_)
          .hint("include session flags in memfiles")
          .toggle("restore actors", actors_)
          .hint("restore scene actors when loading a memfile")
          .back("return");
      for (usize i = 0; i < kMemfileSlots; ++i) {
        m.dynamic_value(
            kSlotRowLabels[i],
            [](void* ctx, StringSink& out) noexcept {
              const auto packed = reinterpret_cast<usize>(ctx);
              g_memfile.format_slot_text(packed, out);
            },
            reinterpret_cast<void*>(i), false);
      }
      m.dynamic_value(
           "status",
           [](void* ctx, StringSink& out) noexcept {
             const auto* self = static_cast<const MemfileFeature*>(ctx);
             out.append(self->status_text().empty() ? "ready" : self->status_text());
           },
           this, false)
          .footer_rows(kMemfileSlots + 1);
    });
  });
}

bool MemfileFeature::on_remote(std::string_view cmd, std::string_view args,
                               StringSink& out) noexcept {
  if (cmd != "memfile")
    return false;

  auto next_tok = [](std::string_view& s) noexcept -> std::string_view {
    while (!s.empty() && s.front() == ' ')
      s.remove_prefix(1);
    usize sp = 0;
    while (sp < s.size() && s[sp] != ' ')
      ++sp;
    auto tok = s.substr(0, sp);
    s.remove_prefix(sp);
    return tok;
  };

  auto sub = next_tok(args);
  auto parse_slot = [&](std::string_view tok) noexcept -> usize {
    if (tok.empty())
      return active_slot_;
    const int n = static_cast<int>(tok[0] - '1');
    return (n >= 0 && n < static_cast<int>(kMemfileSlots)) ? static_cast<usize>(n) : active_slot_;
  };

  if (sub == "save") {
    const usize idx = parse_slot(next_tok(args));
    out.append(save_slot(idx) ? "ok" : "err");
    return true;
  }
  if (sub == "load") {
    const usize idx = parse_slot(next_tok(args));
    out.append(load_slot(idx) ? "ok" : "err");
    return true;
  }
  if (sub == "slot") {
    auto tok = next_tok(args);
    if (!tok.empty())
      active_slot_ = parse_slot(tok);
    out.append_int(static_cast<i64>(active_slot_ + 1));
    return true;
  }
  if (sub == "status") {
    out.append(status_.empty() ? "idle" : status_.view());
    return true;
  }
  if (sub == "clear") {
    clear_slot(parse_slot(next_tok(args)));
    out.append("ok");
    return true;
  }
  if (sub == "fast") {
    auto tok = next_tok(args);
    if (!tok.empty())
      fast_reload_ = (tok != "0" && tok != "off");
    out.append(fast_reload_ ? "on" : "off");
    return true;
  }
  if (sub == "session") {
    auto tok = next_tok(args);
    if (!tok.empty())
      session_ = (tok != "0" && tok != "off");
    out.append(session_ ? "on" : "off");
    return true;
  }
  if (sub == "actors") {
    auto tok = next_tok(args);
    if (!tok.empty())
      actors_ = (tok != "0" && tok != "off");
    out.append(actors_ ? "on" : "off");
    return true;
  }
  out.append("usage: memfile <save|load|slot|clear|status|fast|session|actors> [1-5]");
  return true;
}

}  // namespace gz::features
