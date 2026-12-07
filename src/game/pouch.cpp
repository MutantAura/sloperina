#include "game/pouch.hpp"

// TODO(PORT_TODO PT-09): L2->L4 layer violation — accept game::GameEnv instead of app::runtime_state().
// TODO(PORT_TODO PT-15): Replace ad-hoc reinterpret_cast function calls with call_game<Sig>().
// TODO(PORT_TODO PT-19): Audit parity with master pouch.c (multi-frame JobQueue mutations & equips).
#include "app/runtime.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/patch_abi.hpp"
#include "platform/libc_imports.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

struct PouchName {
  char* top;
  i32 size;
  char buf[0x80];

  void set(std::string_view item) noexcept {
    const usize n = item.size() < sizeof(buf) - 1 ? item.size() : sizeof(buf) - 1;
    if (n > 0)
      memcpy(buf, item.data(), n);
    buf[n] = '\0';
    top = buf;
    size = static_cast<i32>(sizeof(buf));
  }
};

uptr pouch_manager() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->pouch_mgr_ptr)
    return 0;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->pouch_mgr_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return 0;
  auto mgr = mem.read_ptr(*holder);
  return (mgr.has_value() && *mgr >= 0x1000u) ? *mgr : 0;
}

}  // namespace

i32 pouch_stock(std::string_view item) noexcept {
  auto gd = active_gamedata();
  if (!gd.has_value())
    return -1;
  FixedString<160> key("PouchData.");
  key.append(item);
  key.append(".StockNum");
  return gd->get_int(murmur3(key.view())).value_or(-1);
}

bool pouch_add_now(std::string_view item, bool equip_direct) noexcept {
  const auto& rt = app::runtime_state();
  const uptr mgr = pouch_manager();
  if (!mgr || !rt.build->pouch_add)
    return false;

  PouchName name{};
  name.set(item);

  using AddFn = bool (*)(void*, PouchName*, i32, i32, i64, i32, i32, bool, bool);
  const bool ok = reinterpret_cast<AddFn>(rt.main_base + rt.build->pouch_add)(
      reinterpret_cast<void*>(mgr), &name, 0, 1, 0, 0, 0, equip_direct, false);

  if (rt.build->pouch_notify && rt.build->pouch_notify_ptr) {
    auto target = platform::safe_mem().read_ptr(rt.main_base + rt.build->pouch_notify_ptr);
    if (target.has_value() && *target >= 0x1000u) {
      using NotifyFn = void (*)(void*, PouchName*, bool, i64);
      reinterpret_cast<NotifyFn>(rt.main_base + rt.build->pouch_notify)(
          reinterpret_cast<void*>(*target), &name, ok, 0);
    }
  }
  return ok;
}

bool pouch_remove_now(std::string_view item) noexcept {
  const auto& rt = app::runtime_state();
  const uptr mgr = pouch_manager();
  if (!mgr || !rt.build->pouch_remove)
    return false;

  PouchName name{};
  name.set(item);
  using RemoveFn = void (*)(void*, PouchName*, i32, i32, i32, i32);
  reinterpret_cast<RemoveFn>(rt.main_base + rt.build->pouch_remove)(
      reinterpret_cast<void*>(mgr), &name, 1, 0, 0, 0);
  return true;
}

void pouch_refresh_ui() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->ui_mgr_ptr)
    return;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->ui_mgr_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return;
  auto ui_mgr = mem.read_ptr(*holder);
  if (!ui_mgr.has_value() || *ui_mgr < 0x1000u)
    return;

  // UIMgr holds screen pointers in an array at +0x18 (count at +0x10).
  auto count = mem.read<i32>(*ui_mgr + 0x10);
  auto arr = mem.read_ptr(*ui_mgr + 0x18);
  if (!count || *count <= 0 || *count > 256 || !arr || *arr < 0x1000u)
    return;

  const uptr vt_dpad = rt.main_base + rt.build->vt_dpad;
  const uptr vt_hud = rt.main_base + rt.build->vt_hud;
  const uptr vt_map = rt.main_base + rt.build->vt_map_screen;
  for (i32 i = 0; i < *count; ++i) {
    auto scr = mem.read_ptr(*arr + static_cast<usize>(i) * 8u);
    if (!scr || *scr < 0x1000u)
      continue;
    auto vt = mem.read_ptr(*scr);
    if (!vt || (*vt != vt_dpad && *vt != vt_hud && *vt != vt_map))
      continue;
    auto fn = mem.read_ptr(*vt + kUiRefreshSlot * 8u);
    if (fn && *fn >= 0x1000u) {
      using RefreshFn = void (*)(uptr);
      reinterpret_cast<RefreshFn>(*fn)(*scr);
    }
  }
}

}  // namespace gz::game
