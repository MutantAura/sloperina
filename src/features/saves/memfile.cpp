#include "features/saves/memfile.hpp"

#include <array>
#include <cstring>

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "features/scene/quests.hpp"
#include "features/scene/warp.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/fs.hpp"
#include "platform/memory.hpp"
#include "platform/svc.hpp"

namespace gz::features {

namespace {

constexpr u32 kGdMgrFileCount = 0xCC0u;
constexpr u32 kGdMgrFilesPtr = 0xCC8u;
constexpr u32 kGdDescStride = 0x80u;
constexpr u32 kGdDescBufSize = 0x50u;
constexpr u32 kGdDescWritten = 0x58u;
constexpr u32 kGdDescFlags = 0x78u;
constexpr u8 kGdFlagSaveWork = 0x04u;
constexpr u32 kGdMaxSaveBuf = 4u << 20;

constexpr u32 kFieldReqResetGimmick = murmur3("DebugParam.IsRequestedResetGimmick");
constexpr u32 kFieldAlreadyResetLoad = murmur3("Sequence_IsAlreadyResetForLoadSave");

constinit MemfileFeature g_memfile{};

uptr gd_file0_desc(uptr& mgr_out, u32& buf_size_out) noexcept {
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return 0;
  const uptr mgr = gd->manager();
  if (!mgr)
    return 0;
  auto& mem = platform::safe_mem();
  auto count = mem.read<u32>(mgr + kGdMgrFileCount);
  auto files = mem.read_ptr(mgr + kGdMgrFilesPtr);
  if (!count || *count == 0 || !files || (*files & 7u) != 0 ||
      !mem.is_mapped(*files, kGdDescStride, platform::svc::kPermR | platform::svc::kPermW)) {
    return 0;
  }
  auto buf_size = mem.read<u32>(*files + kGdDescBufSize);
  if (!buf_size || *buf_size < 64u || *buf_size > kGdMaxSaveBuf)
    return 0;
  mgr_out = mgr;
  buf_size_out = *buf_size;
  return *files;
}

// TODO(PORT_TODO PT-15): Replace ad-hoc reinterpret_cast calls (wm_on_save/load, navi, gd_request_save/load)
// with checked call_game<Sig>().
// TODO(PORT_TODO PT-17): Wrap FixedPool staging/slot blobs in RAII PoolBuf instead of manual pool_.free().
// TODO(PORT_TODO PT-19): Audit parity with master memfile.c (actor, Blackboard, held-actor & Cucco capture).
void world_hook(u32 fn_off) noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->wm_ptr || !fn_off)
    return;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->wm_ptr);
  if (!holder || *holder < 0x1000u)
    return;
  auto wm = mem.read_ptr(*holder);
  if (!wm || *wm < 0x1000u)
    return;
  using VoidFn = void (*)(uptr);
  reinterpret_cast<VoidFn>(rt.main_base + fn_off)(*wm);
}

void navi_on_load() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->navi_scene_ptr || !rt.build->navi_get ||
      !rt.build->navi_on_load) {
    return;
  }
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->navi_scene_ptr);
  if (!holder || *holder < 0x1000u)
    return;
  auto scene = mem.read_ptr(*holder);
  if (!scene || *scene < 0x1000u)
    return;
  using GetFn = uptr (*)(uptr);
  using LoadFn = void (*)(uptr);
  const uptr navi = reinterpret_cast<GetFn>(rt.main_base + rt.build->navi_get)(*scene);
  if (navi >= 0x1000u)
    reinterpret_cast<LoadFn>(rt.main_base + rt.build->navi_on_load)(navi);
}

// TODO(PORT_TODO PT-12): Replace void* slot-index casts with SmallAction lambdas.
void act_save(void* ctx) noexcept { (void)g_memfile.save_slot(reinterpret_cast<uptr>(ctx)); }
void act_load(void* ctx) noexcept { (void)g_memfile.load_slot(reinterpret_cast<uptr>(ctx)); }

}  // namespace

MemfileFeature& memfile_feature() noexcept { return g_memfile; }

void MemfileFeature::clear_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return;
  auto& s = slots_[idx];
  if (s.gd_blob) {
    pool_.free(s.gd_blob);
    s.gd_blob = nullptr;
    s.gd_blob_size = 0;
  }
  s.occupied = false;
  s.map.clear();
}

bool MemfileFeature::save_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots || !std::holds_alternative<Idle>(state_))
    return false;
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return false;

  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value() || map->empty())
    return false;

  clear_slot(idx);
  auto& s = slots_[idx];
  s.occupied = true;
  s.map = *map;
  if (auto p = game::link_drawn_pos(); p.has_value())
    s.pos = *p;
  if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max) {
    s.hp_cur = *hp->cur;
    s.hp_max = *hp->max;
  }
  if (auto child = gd->get_bool(game::field::kIsChildhood); child.has_value())
    s.is_child = *child;

  // Flush WorldMgr clock & kick GameDataMgr binary serializer into our 4 MiB FixedPool.
  const auto& rt = app::runtime_state();
  uptr mgr = 0;
  u32 buf_size = 0;
  if (rt.build && rt.build->gd_request_save && gd_file0_desc(mgr, buf_size)) {
    world_hook(rt.build->wm_on_save);
    if (auto* staging = static_cast<u8*>(pool_.alloc(buf_size))) {
      using ReqSaveFn = bool (*)(void*, void*, int);
      if (reinterpret_cast<ReqSaveFn>(rt.main_base + rt.build->gd_request_save)(
              reinterpret_cast<void*>(mgr), staging, 0)) {
        SavingGd sg{};
        sg.slot_idx = idx;
        sg.staging = staging;
        sg.staging_cap = buf_size;
        sg.timeout.start(180);
        state_ = sg;
      } else {
        pool_.free(staging);
      }
    }
  }
  return true;
}

bool MemfileFeature::load_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots || !slots_[idx].occupied || !std::holds_alternative<Idle>(state_))
    return false;
  const auto& s = slots_[idx];
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return false;

  const auto cur_map = gd->get_str(game::field::kCurrentMap);
  const bool cur_child = gd->get_bool(game::field::kIsChildhood).value_or(true);
  const bool same_map_age = cur_map.has_value() && *cur_map == s.map.view() && cur_child == s.is_child;

  // If we have a captured GameData binary blob, trigger GameDataMgr::requestLoad first.
  const auto& rt = app::runtime_state();
  uptr mgr = 0;
  u32 buf_size = 0;
  if (s.gd_blob && s.gd_blob_size > 0 && rt.build && rt.build->gd_request_load &&
      gd_file0_desc(mgr, buf_size)) {
    using ReqLoadFn = bool (*)(void*, const void*, int);
    if (reinterpret_cast<ReqLoadFn>(rt.main_base + rt.build->gd_request_load)(
            reinterpret_cast<void*>(mgr), s.gd_blob, 0)) {
      LoadingGd lg{};
      lg.slot_idx = idx;
      lg.fast_reload = same_map_age;
      lg.timeout.start(120);
      state_ = lg;
      return true;
    }
  }

  // Direct fallback (no GD blob): fast gimmick reset or silent full warp.
  if (same_map_age) {
    (void)gd->set_bool(kFieldReqResetGimmick, true);
  } else {
    (void)gd->set_bool(game::field::kIsChildhood, s.is_child);
    (void)gd->set_bool(kFieldAlreadyResetLoad, true);
    warp_feature().start_warp(s.map.view(), "StartPos_Default", false, {}, true);
  }
  Settling st{};
  st.slot_idx = idx;
  st.settle.start(same_map_age ? 15u : 2u * kGameFps);
  state_ = st;
  return true;
}

bool MemfileFeature::export_slot(usize idx, platform::IFileSystem& fs,
                                 std::string_view path) noexcept {
  if (idx >= kMemfileSlots || !slots_[idx].occupied)
    return false;
  const usize cap = slots_[idx].gd_blob_size + 4096;
  auto* buf = static_cast<u8*>(pool_.alloc(cap));
  if (!buf)
    return false;
  auto sz = encode_szm(slots_[idx], {buf, cap});
  bool ok = false;
  if (sz.has_value()) {
    (void)fs.create_dir(app::kSettingsDir);
    ok = fs.write_file(path, {buf, *sz}).has_value();
  }
  pool_.free(buf);
  return ok;
}

bool MemfileFeature::import_slot(usize idx, platform::IFileSystem& fs,
                                 std::string_view path) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  constexpr usize kCap = 1u << 20;  // 1 MiB max .szm import
  auto* buf = static_cast<u8*>(pool_.alloc(kCap));
  if (!buf)
    return false;
  auto n = fs.read_file(path, {buf, kCap});
  bool ok = false;
  if (n.has_value())
    ok = decode_szm({buf, *n}, slots_[idx], pool_).has_value();
  pool_.free(buf);
  return ok;
}

void MemfileFeature::on_frame(bool /*menu_open*/) noexcept {
  const auto& rt = app::runtime_state();
  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](SavingGd& sg) {
            uptr mgr = 0;
            u32 buf_size = 0;
            const uptr desc0 = gd_file0_desc(mgr, buf_size);
            auto& mem = platform::safe_mem();
            const u8 flags = desc0 ? mem.read<u8>(desc0 + kGdDescFlags).value_or(0) : 0;
            if (desc0 && (flags & kGdFlagSaveWork) == 0) {
              const u32 written = mem.read<u32>(desc0 + kGdDescWritten).value_or(0);
              const usize final_sz =
                  (written > 0 && written <= sg.staging_cap) ? written : sg.staging_cap;
              auto& s = slots_[sg.slot_idx];
              if (auto* shrunk = static_cast<u8*>(pool_.alloc(final_sz))) {
                std::memcpy(shrunk, sg.staging, final_sz);
                pool_.free(sg.staging);
                s.gd_blob = shrunk;
                s.gd_blob_size = final_sz;
              } else {
                s.gd_blob = sg.staging;
                s.gd_blob_size = final_sz;
              }
              state_ = Idle{};
              return;
            }
            if (sg.timeout.tick()) {
              pool_.free(sg.staging);
              state_ = Idle{};
            }
          },
          [&](LoadingGd& lg) {
            if (!lg.timeout.tick()) {
              // Wait a few frames for GameDataMgr deserialize, then notify WorldMgr/Navi/Quests.
              if (lg.timeout.remaining > 115)
                return;
            }
            world_hook(rt.build ? rt.build->wm_on_load : 0);
            navi_on_load();
            (void)quests_feature().sync_on_load();

            const auto& s = slots_[lg.slot_idx];
            if (auto gd = game::active_gamedata(); gd.has_value()) {
              if (lg.fast_reload) {
                (void)gd->set_bool(kFieldReqResetGimmick, true);
              } else {
                (void)gd->set_bool(game::field::kIsChildhood, s.is_child);
                (void)gd->set_bool(kFieldAlreadyResetLoad, true);
                warp_feature().start_warp(s.map.view(), "StartPos_Default", false, {}, true);
              }
            }
            Settling st{};
            st.slot_idx = lg.slot_idx;
            st.settle.start(lg.fast_reload ? 15u : 2u * kGameFps);
            state_ = st;
          },
          [&](Settling& st) {
            if (!st.settle.tick())
              return;
            const auto& s = slots_[st.slot_idx];
            if (auto cct = game::link_cct(); cct.has_value()) {
              (void)game::cct_set_velocity(*cct, {0.0f, 0.0f, 0.0f});
              (void)game::cct_set_position(*cct, s.pos);
            }
            if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max && s.hp_max > 0) {
              *hp->max = s.hp_max;
              *hp->cur = s.hp_cur;
            }
            state_ = Idle{};
          },
      },
      state_);
}

void MemfileFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("save / memfile management", [](app::MenuBuilder& saves) {
    saves.submenu("memfiles", [](app::MenuBuilder& sub) {
      sub.heading("slots")
          .action("save slot 0", act_save, reinterpret_cast<void*>(0))
          .action("load slot 0", act_load, reinterpret_cast<void*>(0))
          .action("save slot 1", act_save, reinterpret_cast<void*>(1))
          .action("load slot 1", act_load, reinterpret_cast<void*>(1))
          .action("save slot 2", act_save, reinterpret_cast<void*>(2))
          .action("load slot 2", act_load, reinterpret_cast<void*>(2))
          .action("save slot 3", act_save, reinterpret_cast<void*>(3))
          .action("load slot 3", act_load, reinterpret_cast<void*>(3));
    });
  });
}

bool MemfileFeature::on_remote(std::string_view cmd, std::string_view args,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "memfile"))
    return false;
  const usize sp = args.find(' ');
  const std::string_view sub = (sp == std::string_view::npos) ? args : args.substr(0, sp);
  const std::string_view rest =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(args.substr(sp + 1));
  const usize idx = static_cast<usize>(parse_u64(rest, 10).value_or(0));

  if (iequals(sub, "save")) {
    out.append(save_slot(idx) ? "memfile saved\n" : "memfile save failed\n");
    return true;
  }
  if (iequals(sub, "load")) {
    out.append(load_slot(idx) ? "memfile loading\n" : "memfile load failed\n");
    return true;
  }
  out.append("err: memfile <save|load> <0..3>\n");
  return true;
}

}  // namespace gz::features
