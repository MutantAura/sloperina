#include "game/events.hpp"

#include <array>

// TODO(PORT_TODO PT-09): L2->L4 layer violation — accept game::GameEnv instead of app::runtime_state().
// TODO(PORT_TODO PT-15): Replace ad-hoc reinterpret_cast calls with call_game<Sig>().
// TODO(PORT_TODO PT-17): Wrap EventRequest ctor/sub-dtors in a small RAII guard.
#include "app/runtime.hpp"
#include "core/string.hpp"
#include "game/patch_abi.hpp"
#include "platform/libc_imports.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr u32 kStringCapOff = 0x8;
constexpr u32 kReqParamsCap = 0x0;
constexpr u32 kParamType = 0x0;
constexpr u32 kParamName = 0x8;
constexpr u32 kParamValue = 0x98;
constexpr u32 kVtableFirstEntry = 0x10;

alignas(16) std::array<u8, kEventReqSize> g_request{};
FixedString<72> g_map_buf{};
FixedString<72> g_spawn_buf{};
FixedString<72> g_spawn_air_buf{};
FixedString<72> g_arrival_buf{};

void set_game_string(u8* field, std::string_view src) noexcept {
  char* dst = *reinterpret_cast<char**>(field);
  const u32 cap = *reinterpret_cast<const u32*>(field + kStringCapOff);
  if (!dst || cap == 0)
    return;
  const usize n = src.size() < cap - 1 ? src.size() : cap - 1;
  if (n > 0)
    memcpy(dst, src.data(), n);
  dst[n] = '\0';
}

bool add_param(std::string_view name, u32 type, const void* value) noexcept {
  auto* count = reinterpret_cast<u32*>(g_request.data() + kEventReqNParams);
  const u32 cap = *reinterpret_cast<const u32*>(g_request.data() + kReqParamsCap);
  u8* arr = *reinterpret_cast<u8**>(g_request.data() + kEventReqParams);
  if (!arr || *count >= cap)
    return false;
  u8* entry = arr + static_cast<usize>(*count) * kEventParamSize;
  set_game_string(entry + kParamName, name);
  *reinterpret_cast<u32*>(entry + kParamType) = type;
  if (type == kEventParamBool)
    *reinterpret_cast<u8*>(entry + kParamValue) = *static_cast<const bool*>(value) ? 1u : 0u;
  else
    *reinterpret_cast<const void**>(entry + kParamValue) = value;
  ++(*count);
  return true;
}

}  // namespace

bool event_running() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base)
    return false;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->event_mgr_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return false;
  auto mgr = mem.read_ptr(*holder);
  if (!mgr.has_value() || *mgr < 0x1000u)
    return false;
  auto running = mem.read_ptr(*mgr + 0x68u);
  return running.has_value() && *running != 0;
}

bool request_banc_change(std::string_view map_name, std::string_view spawn_name,
                         std::string_view arrival_event) noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base)
    return false;
  auto& mem = platform::safe_mem();
  auto holder = mem.read_ptr(rt.main_base + rt.build->event_mgr_ptr);
  if (!holder.has_value() || *holder < 0x1000u)
    return false;
  auto mgr = mem.read_ptr(*holder);
  if (!mgr.has_value() || *mgr < 0x1000u)
    return false;

  using CtorFn = void (*)(void*);
  using SubmitFn = bool (*)(void*, void*);
  using DtorFn = void (*)(void*);

  memset(g_request.data(), 0, g_request.size());
  reinterpret_cast<CtorFn>(rt.main_base + rt.build->event_req_ctor)(g_request.data());
  set_game_string(g_request.data() + kEventReqName, "Dm_SY_BancChangeGo");

  g_map_buf.assign(map_name);
  g_spawn_buf.assign(spawn_name);
  g_spawn_air_buf.assign(spawn_name);
  g_spawn_air_buf.append("_Air");
  g_arrival_buf.assign(arrival_event);
  const bool check_air = false;

  bool ok = add_param("NextBanc", kEventParamString, g_map_buf.c_str()) &&
            add_param("NextStartPos", kEventParamString, g_spawn_buf.c_str()) &&
            add_param("NextStartPosAir", kEventParamString, g_spawn_air_buf.c_str()) &&
            add_param("BootEventName", kEventParamString, g_arrival_buf.c_str()) &&
            add_param("IsCheckAir", kEventParamBool, &check_air);

  if (ok) {
    ok = reinterpret_cast<SubmitFn>(rt.main_base + rt.build->event_req_submit)(
        reinterpret_cast<void*>(*mgr), g_request.data());
  }

  const uptr base_vt = rt.main_base + rt.build->event_req_sub_vt + kVtableFirstEntry;
  auto dtor = reinterpret_cast<DtorFn>(rt.main_base + rt.build->event_req_sub_dtor);
  *reinterpret_cast<uptr*>(g_request.data() + kEventReqSubB) = base_vt;
  dtor(g_request.data() + kEventReqSubB);
  *reinterpret_cast<uptr*>(g_request.data() + kEventReqSubA) = base_vt;
  dtor(g_request.data() + kEventReqSubA);
  return ok;
}

}  // namespace gz::game
