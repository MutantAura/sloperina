#include "game/nav_state.hpp"

#include "game/env.hpp"

namespace gz::game {

namespace {

constexpr u32 kUiMgrScreenCountOff = 0x08;
constexpr u32 kUiMgrScreensOff = 0x10;
constexpr u32 kUiMaxScreens = 256;
constexpr std::string_view kWindowName = "MessageDialog_00";
constexpr std::string_view kWheelName = "ShortCut_00";
constexpr std::string_view kMsgPrefix = "EventFlowMsg/";

constinit uptr g_cached_window = 0;
constinit uptr g_cached_wheel = 0;

template <usize N>
bool read_cstr(uptr addr, FixedString<N>& out) noexcept {
  out.clear();
  if (addr < 0x1000u)
    return false;
  const auto& env = active_env();
  auto p = env.ptr<char>(addr);
  for (usize i = 0; i + 1 < N; ++i) {
    auto ch = p.read_at<char>(static_cast<u32>(i));
    if (!ch.has_value())
      break;
    if (*ch == '\0')
      break;
    out.push_back(*ch);
  }
  return !out.empty();
}

bool screen_is_named(uptr screen_addr, std::string_view want) noexcept {
  const auto& env = active_env();
  auto name_ptr = env.ptr<void>(screen_addr).read_at<uptr>(env.build->ui_screen_name);
  if (!name_ptr.has_value())
    return false;
  FixedString<40> name;
  return read_cstr(*name_ptr, name) && name.view() == want;
}

uptr find_screen_by_name(std::string_view want) noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  auto mgr = env.main_ptr<void>(env.build->ui_mgr_ptr)
                 .follow<void>(0)
                 .and_then([](auto h) { return h.template follow<void>(0); });
  if (!mgr.has_value())
    return 0;
  auto count = mgr->read_at<u32>(kUiMgrScreenCountOff);
  auto screens = mgr->follow<void>(kUiMgrScreensOff);
  if (!count.has_value() || !screens.has_value())
    return 0;
  const u32 n = *count < kUiMaxScreens ? *count : kUiMaxScreens;
  for (u32 i = 0; i < n; ++i) {
    auto scr = screens->read_at<uptr>(i * 8u);
    if (scr.has_value() && *scr >= 0x1000u && screen_is_named(*scr, want))
      return *scr;
  }
  return 0;
}

uptr cached_screen(uptr& cache, std::string_view want) noexcept {
  if (cache != 0 && screen_is_named(cache, want))
    return cache;
  cache = find_screen_by_name(want);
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
      .read_at<u32>(env.build->ui_screen_phase)
      .transform([](u32 v) { return static_cast<i32>(v >> 16); })
      .value_or(-1);
}

bool dialog_read(DialogInfo& out) noexcept {
  out = {};
  const auto& env = active_env();
  if (!env)
    return false;
  const uptr w = cached_screen(g_cached_window, kWindowName);
  if (!w)
    return false;

  auto wp = env.ptr<void>(w);
  auto raw = wp.read_at<u32>(env.build->msgdlg_state);
  auto cursor = wp.read_at<u32>(env.build->msgdlg_cursor);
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

  if (out.state != DialogState::Closed) {
    auto msg_ptr = wp.read_at<uptr>(env.build->msgdlg_message);
    if (msg_ptr.has_value()) {
      FixedString<128> full;
      if (read_cstr(*msg_ptr, full)) {
        std::string_view sv = full.view();
        if (sv.starts_with(kMsgPrefix))
          sv.remove_prefix(kMsgPrefix.size());
        out.msg.assign(sv);
      }
    }
  }
  return true;
}

std::string_view dialog_state_name(DialogState state) noexcept {
  switch (state) {
    case DialogState::Unknown: return "?";
    case DialogState::Closed: return "closed";
    case DialogState::Typing: return "typing";
    case DialogState::Waiting: return "waiting";
    case DialogState::Turning: return "turning";
    case DialogState::ChoiceOpening: return "choices";
    case DialogState::Choice: return "choice";
    case DialogState::Other: return "other";
  }
  return "?";
}

}  // namespace gz::game
