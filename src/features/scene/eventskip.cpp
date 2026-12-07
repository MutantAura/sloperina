#include "features/scene/eventskip.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/env.hpp"

namespace gz::features {

namespace {

constexpr u32 kMgrEvent = 0x68;
constexpr u32 kMgrFlags = 0xB8;
constexpr u32 kMgrBusy = 1u << 14;
constexpr isize kFlowCountOff = -8;
constexpr u32 kFlowIndexOff = 0x60;
constexpr u32 kFlowNameOff = 0x28;
constexpr u32 kFlowPlayer = 0x220;
constexpr u32 kFlowFlags = 0x3B8;
constexpr u64 kFlowTimeline = 1ull << 25;
constexpr u64 kFlowStop = 1ull << 11;
constexpr u32 kEventEndRequested = 0xF24;
constexpr u32 kPlayerRequests = 0x28;
constexpr u32 kPlayerSkipReq = 1u << 5;
constexpr u32 kPlayerState = 0x2C;
constexpr u32 kPlayerSkipSlot = 11;
constexpr u32 kRepeatFrames = 180;
constexpr u32 kGiveUpFrames = kRepeatFrames * 10;

constinit EventSkipFeature g_eventskip{};

void act_skip(void*) noexcept { (void)g_eventskip.skip_now(); }

uptr event_manager() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->event_mgr_ptr || !env.build->event_flows) {
    return 0;
  }
  auto holder = env.main_ptr<uptr>(env.build->event_mgr_ptr).read();
  if (!holder.has_value() || *holder < 0x1000u)
    return 0;
  auto mgr = env.mem->read_ptr(*holder);
  return (mgr.has_value() && *mgr >= 0x1000u) ? *mgr : 0;
}

}  // namespace

EventSkipFeature& eventskip_feature() noexcept { return g_eventskip; }

FixedString<64> EventSkipFeature::flow_name() const noexcept {
  FixedString<64> out{};
  const auto env = game::active_env();
  const uptr mgr = event_manager();
  if (!env.mem || !mgr)
    return out;
  auto& mem = *env.mem;
  auto ev = mem.read_ptr(mgr + kMgrEvent);
  if (!ev.has_value() || *ev < 0x1000u)
    return out;
  const uptr flows_at = *ev + env.build->event_flows;
  auto flows = mem.read_ptr(flows_at);
  auto count = mem.read<i32>(static_cast<uptr>(static_cast<isize>(flows_at) + kFlowCountOff));
  auto cur = mem.read<u32>(flows_at + kFlowIndexOff);
  if (!flows || *flows < 0x1000u || !count || *count < 1 || *count > 64 || !cur ||
      *cur >= static_cast<u32>(*count)) {
    return out;
  }
  auto cur_flow = mem.read_ptr(*flows + static_cast<usize>(*cur) * 8u);
  if (!cur_flow || *cur_flow < 0x1000u)
    return out;
  auto name_ptr = mem.read_ptr(*cur_flow + kFlowNameOff);
  if (!name_ptr || *name_ptr < 0x1000u)
    return out;
  u8 buf[64]{};
  if (mem.read_bytes(*name_ptr, {buf, 63}).has_value()) {
    buf[63] = 0;
    out.assign(reinterpret_cast<const char*>(buf));
  }
  return out;
}

bool EventSkipFeature::skip_now() noexcept {
  const auto env = game::active_env();
  const uptr mgr = event_manager();
  if (!env.mem || !mgr)
    return false;
  auto& mem = *env.mem;
  auto ev = mem.read_ptr(mgr + kMgrEvent);
  if (!ev.has_value() || *ev < 0x1000u)
    return false;

  const uptr flows_at = *ev + env.build->event_flows;
  auto flows = mem.read_ptr(flows_at);
  auto count = mem.read<i32>(static_cast<uptr>(static_cast<isize>(flows_at) + kFlowCountOff));
  auto cur = mem.read<u32>(flows_at + kFlowIndexOff);
  if (!flows || *flows < 0x1000u || !count || *count < 1 || *count > 64 || !cur ||
      *cur >= static_cast<u32>(*count)) {
    return false;
  }

  bool skipped_timeline = false;
  for (i32 i = 0; i < *count; ++i) {
    auto flow = mem.read_ptr(*flows + static_cast<usize>(i) * 8u);
    if (!flow || *flow < 0x1000u)
      continue;
    auto flags = mem.read<u64>(*flow + kFlowFlags);
    auto player = mem.read_ptr(*flow + kFlowPlayer);
    if (!flags || !player || *player < 0x1000u)
      continue;

    if ((*flags & kFlowTimeline) != 0) {
      auto vt = mem.read_ptr(*player);
      auto st = mem.read<u32>(*player + kPlayerState);
      if (vt && *vt >= 0x1000u && st && *st == 3u) {
        auto fn = mem.read_ptr(*vt + kPlayerSkipSlot * 8u);
        if (fn && *fn >= 0x1000u) {
          using SkipFn = void (*)(uptr);
          reinterpret_cast<SkipFn>(*fn)(*player);
          auto req = mem.read<u32>(*player + kPlayerRequests);
          if (req && (*req & kPlayerSkipReq) != 0)
            skipped_timeline = true;
        }
      }
    }
  }

  if (skipped_timeline) {
    waiting_ = true;
    repeat_ = true;
    waited_ = 0;
    return true;
  }

  auto cur_flow = mem.read_ptr(*flows + static_cast<usize>(*cur) * 8u);
  if (cur_flow && *cur_flow >= 0x1000u) {
    if (auto flags = mem.read<u64>(*cur_flow + kFlowFlags); flags.has_value())
      (void)mem.write<u64>(*cur_flow + kFlowFlags, *flags | kFlowStop);
    (void)mem.write<u8>(*ev + kEventEndRequested, 1u);
    waiting_ = true;
    repeat_ = false;
    waited_ = 0;
    return true;
  }
  return false;
}

void EventSkipFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open && app::binds().triggered(app::Command::EndCutscene))
    (void)skip_now();
  if (!waiting_)
    return;
  const auto env = game::active_env();
  const uptr mgr = event_manager();
  if (!env.mem) {
    waiting_ = false;
    return;
  }
  auto& mem = *env.mem;
  const bool running = mgr && mem.read_ptr(mgr + kMgrEvent).value_or(0) != 0;
  const bool busy = mgr && (mem.read<u32>(mgr + kMgrFlags).value_or(0) & kMgrBusy) != 0;
  if (!running && !busy) {
    waiting_ = false;
    return;
  }
  if (++waited_ >= kGiveUpFrames) {
    waiting_ = false;
    return;
  }
  if (repeat_ && (waited_ % kRepeatFrames) == 0)
    (void)skip_now();
}

void EventSkipFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [](app::MenuBuilder& scene) {
    scene.action("end cutscene", act_skip)
        .hint("skip the cutscene currently playing");
  });
}

bool EventSkipFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                                 StringSink& out) noexcept {
  if (!iequals(cmd, "eventskip") && !iequals(cmd, "skip"))
    return false;
  out.append(skip_now() ? "eventskip ok\n" : "eventskip: no event\n");
  return true;
}

}  // namespace gz::features
