#include "game/pouch.hpp"

// TODO(PORT_TODO PT-19): Audit parity with master pouch.c (multi-frame JobQueue mutations & equips).
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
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
  const auto& env = active_env();
  if (!env || !env.build->pouch_mgr_ptr)
    return 0;
  auto mgr = env.main_ptr(env.build->pouch_mgr_ptr)
                 .follow()
                 .and_then([](auto holder) { return holder.follow(); });
  return mgr.has_value() ? mgr->addr() : 0;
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
  const auto& env = active_env();
  const uptr mgr = pouch_manager();
  if (!mgr || !env || !env.build->pouch_add)
    return false;

  PouchName name{};
  name.set(item);

  const bool ok = call_game<bool(void*, PouchName*, i32, i32, i64, i32, i32, bool, bool)>(
      env.main_base, env.build->pouch_add, reinterpret_cast<void*>(mgr), &name, 0, 1, 0, 0, 0,
      equip_direct, false);

  if (env.build->pouch_notify && env.build->pouch_notify_ptr) {
    if (auto target = env.main_ptr(*env.build->pouch_notify_ptr).follow(); target.has_value()) {
      call_game<void(void*, PouchName*, bool, i64)>(
          env.main_base, *env.build->pouch_notify, reinterpret_cast<void*>(target->addr()), &name,
          ok, 0);
    }
  }
  return ok;
}

bool pouch_remove_now(std::string_view item) noexcept {
  const auto& env = active_env();
  const uptr mgr = pouch_manager();
  if (!mgr || !env || !env.build->pouch_remove)
    return false;

  PouchName name{};
  name.set(item);
  call_game<void(void*, PouchName*, i32, i32, i32, i32)>(
      env.main_base, env.build->pouch_remove, reinterpret_cast<void*>(mgr), &name, 1, 0, 0, 0);
  return true;
}

void pouch_refresh_ui() noexcept {
  const auto& env = active_env();
  if (!env || !env.build->ui_mgr_ptr)
    return;
  auto ui_mgr = env.main_ptr(env.build->ui_mgr_ptr)
                    .follow()
                    .and_then([](auto holder) { return holder.follow(); });
  if (!ui_mgr.has_value())
    return;

  // UIMgr holds screen pointers in an array at +0x18 (count at +0x10).
  auto count = ui_mgr->read_at<i32>(0x10);
  auto arr = ui_mgr->follow(0x18);
  if (!count || *count <= 0 || *count > 256 || !arr.has_value())
    return;

  const uptr vt_dpad = env.main_base + env.build->vt_dpad;
  const uptr vt_hud = env.main_base + env.build->vt_hud;
  const uptr vt_map = env.main_base + env.build->vt_map_screen;
  for (i32 i = 0; i < *count; ++i) {
    auto scr = arr->follow(static_cast<isize>(i) * 8);
    if (!scr.has_value())
      continue;
    auto vt = scr->follow(0);
    if (!vt.has_value() ||
        (vt->addr() != vt_dpad && vt->addr() != vt_hud && vt->addr() != vt_map)) {
      continue;
    }
    if (auto fn = vt->follow(static_cast<isize>(kUiRefreshSlot) * 8); fn.has_value()) {
      using RefreshFn = void (*)(uptr);
      reinterpret_cast<RefreshFn>(fn->addr())(scr->addr());
    }
  }
}

}  // namespace gz::game
