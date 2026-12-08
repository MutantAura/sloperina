#include "game/events.hpp"

#include <array>

#include "core/alloc.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
#include "game/offsets.hpp"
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

template <typename SetupFn>
bool submit_event_request(std::string_view event_name, SetupFn&& setup) noexcept {
  const auto& env = active_env();
  if (!env)
    return false;
  auto mgr = env.main_ptr(env.build->event_mgr_ptr)
                 .follow()
                 .and_then([](auto holder) { return holder.follow(); });
  if (!mgr.has_value())
    return false;

  memset(g_request.data(), 0, g_request.size());
  call_game<void(void*)>(env.main_base, env.build->event_req_ctor, g_request.data());
  ScopeExit destroy_req([&]() noexcept {
    const uptr base_vt = env.main_base + env.build->event_req_sub_vt + kVtableFirstEntry;
    *reinterpret_cast<uptr*>(g_request.data() + kEventReqSubB) = base_vt;
    call_game<void(void*)>(env.main_base, env.build->event_req_sub_dtor,
                           g_request.data() + kEventReqSubB);
    *reinterpret_cast<uptr*>(g_request.data() + kEventReqSubA) = base_vt;
    call_game<void(void*)>(env.main_base, env.build->event_req_sub_dtor,
                           g_request.data() + kEventReqSubA);
  });
  set_game_string(g_request.data() + kEventReqName, event_name);

  if (!setup(env))
    return false;

  return call_game<bool(void*, void*)>(env.main_base, env.build->event_req_submit,
                                       reinterpret_cast<void*>(mgr->addr()), g_request.data());
}

}  // namespace

std::optional<bool> read_event_running() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  return to_optional(env.main_ptr(env.build->event_mgr_ptr)
                         .follow()
                         .and_then([](auto holder) { return holder.follow(); })
                         .and_then([](auto mgr) { return mgr.template read_at<uptr>(0x68u); }))
      .transform([](uptr event) { return event != 0; });
}

bool request_banc_change(std::string_view map_name, std::string_view spawn_name,
                         std::string_view arrival_event) noexcept {
  return submit_event_request("Dm_SY_BancChangeGo", [&](const GameEnv&) noexcept {
    g_map_buf.assign(map_name);
    g_spawn_buf.assign(spawn_name);
    g_spawn_air_buf.assign(spawn_name);
    g_spawn_air_buf.append("_Air");
    g_arrival_buf.assign(arrival_event);
    const bool check_air = false;

    return add_param("NextBanc", kEventParamString, g_map_buf.c_str()) &&
           add_param("NextStartPos", kEventParamString, g_spawn_buf.c_str()) &&
           add_param("NextStartPosAir", kEventParamString, g_spawn_air_buf.c_str()) &&
           add_param("BootEventName", kEventParamString, g_arrival_buf.c_str()) &&
           add_param("IsCheckAir", kEventParamBool, &check_air);
  });
}

bool request_event(std::string_view event_name) noexcept {
  return submit_event_request(event_name, [](const GameEnv&) noexcept { return true; });
}

bool request_event_from(std::string_view event_name, const Mat34& starter_mtx,
                        uptr starter_actor) noexcept {
  const auto& env = active_env();
  if (!env || off::kEventReqStarterMtx + 0x38u != kEventReqSubA)
    return false;
  return submit_event_request(event_name, [&](const GameEnv& e) noexcept {
    u8* starter = g_request.data() + off::kEventReqStarterMtx;
    memcpy(starter, &starter_mtx.m[0][0], 12 * sizeof(f32));
    if (starter_actor != 0) {
      auto entry = e.ptr(starter_actor).follow(off::kActorHandleEntry);
      if (entry.has_value()) {
        if (auto id = entry->read_at<u32>(0x48u); id.has_value()) {
          const uptr entry_addr = entry->addr();
          const u32 id_val = *id;
          memcpy(starter + 0x38u + 0x08u, &entry_addr, sizeof(entry_addr));
          memcpy(starter + 0x38u + 0x10u, &id_val, sizeof(id_val));
        }
      }
    }
    return true;
  });
}

}  // namespace gz::game
