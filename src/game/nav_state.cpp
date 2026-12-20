#include "game/nav_state.hpp"

#include <algorithm>
#include <array>

#include "game/env.hpp"
#include "game/offsets.hpp"
#include "game/pouch.hpp"

namespace gz::game {

namespace {

constexpr std::string_view kWheelName = "ShortCut_00";

constexpr std::string_view kDialogName = "MessageDialog_00";
constexpr std::string_view kMsgPrefix = "EventFlowMsg/";

constinit uptr g_cached_wheel = 0;
constinit uptr g_cached_dialog = 0;

bool screen_is_named(uptr screen_addr, std::string_view want) noexcept {
  const auto& env = active_env();
  const auto name = env.read_cstr<40>(env.read_ptr(screen_addr + off::kUiScreenName));
  return name.has_value() && !name->empty() && name->view() == want;
}

uptr cached_screen(uptr& cache, std::string_view want) noexcept {
  if (cache != 0 && screen_is_named(cache, want))
    return cache;
  cache = ui_find_screen([want](uptr scr) noexcept { return screen_is_named(scr, want); });
  return cache;
}

}  // namespace

i32 wheel_phase() noexcept {
  const auto& env = active_env();
  if (!env)
    return -1;
  const uptr scr = cached_screen(g_cached_wheel, kWheelName);
  if (!scr)
    return -1;
  return env.ptr<void>(scr)
      .read_at<u32>(off::kUiScreenPhase)
      .transform([](u32 v) { return static_cast<i32>(v >> 16); })
      .value_or(-1);
}

bool read_dialog(Dialog& out) noexcept {
  out = Dialog{};
  const auto& env = active_env();
  if (!env)
    return false;
  const uptr scr = cached_screen(g_cached_dialog, kDialogName);
  if (!scr)
    return false;
  auto w = env.ptr<void>(scr);
  auto raw = w.read_at<u32>(off::kMsgDlgState);
  auto cursor = w.read_at<u32>(off::kMsgDlgCursor);
  if (!raw.has_value() || !cursor.has_value())
    return false;
  out.raw = static_cast<i32>(*raw);
  switch (*raw) {
    case 12: out.state = DialogState::Closed; break;
    case 2: out.state = DialogState::Typing; break;
    case 3: out.state = DialogState::Waiting; break;
    case 6: out.state = DialogState::Turning; break;
    case 5: out.state = DialogState::ChoiceOpening; break;
    case 4: out.state = DialogState::Choice; break;
    default: out.state = DialogState::Other; break;
  }
  if (out.state == DialogState::Choice)
    out.cursor = static_cast<i32>(*cursor & 0xFFu);
  if (out.state == DialogState::Closed)
    return true;
  if (const auto full = env.read_cstr<112>(env.read_ptr(scr + off::kMsgDlgMessage));
      full.has_value() && !full->empty()) {
    std::string_view s = full->view();
    if (s.starts_with(kMsgPrefix))
      s.remove_prefix(kMsgPrefix.size());
    out.msg.assign(s);
  }
  return true;
}

std::string_view dialog_state_name(DialogState state) noexcept {
  static constexpr std::array<std::string_view, 8> kNames = {
      "?", "closed", "typing", "waiting", "turning", "choices", "choice", "other",
  };
  const auto idx = static_cast<usize>(state);
  return idx < kNames.size() ? kNames[idx] : "?";
}

}  // namespace gz::game
