#include "app/remote.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/remote_debug.hpp"
#include "app/remote_menu.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/nav_state.hpp"
#include "game/pause_mgr.hpp"
#include "platform/input.hpp"
#include "render/nvn_hook.hpp"

namespace gz::app {

namespace {

constinit RemoteController g_remote{};
constinit FixedString<4096> g_resp{};  // the response of the script line being run

constexpr i32 kStickMax = 32767;
constexpr i32 kTalkPress = 2;   // talk: frames A is held
constexpr i32 kTalkGap = 6;     // ... and frames between presses
constexpr i32 kTalkQuiet = 10;  // ... frames with no event and no window before it counts as over

// A GameData field given by name (hashed) or as "0x..." hex.
u32 parse_field_hash(std::string_view name) noexcept {
  if (name.starts_with("0x") || name.starts_with("0X"))
    return static_cast<u32>(parse_u64(name, 16).value_or(0));
  return murmur3(name);
}

bool fail(StringSink& out, std::string_view msg) noexcept {
  out.append(msg);
  return false;
}

}  // namespace

RemoteController& remote_controller() noexcept { return g_remote; }

bool remote_toggle_flag(std::string_view name, std::string_view args, bool& flag,
                        StringSink& out) noexcept {
  const auto next = remote_toggle(args, flag);
  if (!next.has_value()) {
    out.append("err: ");
    out.append(name);
    return fail(out, " [on|off]\n");
  }
  const bool changed = *next != flag;
  flag = *next;
  out.append(name);
  out.append(flag ? "=on\n" : "=off\n");
  return changed;
}

// "input <buttons|-|off> [ls <x> <y>] [rs <x> <y>] [for <frames>]" (master remote.c run_input):
// buttons are bind names joined with '+', a number, or '-' for none; "for 0" lasts until changed.
bool RemoteController::run_input(std::string_view args, StringSink& out) noexcept {
  if (!arb_) {
    return fail(out, "err: input unavailable\n");
  }
  std::string_view rest = args;
  const std::string_view buttons = next_token(rest);
  if (iequals(buttons, "off")) {
    arb_->clear_remote();
    input_frames_ = 0;
    out.append("input off\n");
    return true;
  }
  u32 mask = 0;
  if (buttons.empty()) {
    return fail(out, "err: input <buttons|-|off> [ls x y] [rs x y] [for frames]\n");
  }
  if (buttons != "-" && !iequals(buttons, "none")) {
    if (auto num = parse_u64(buttons, 0); num.has_value())
      mask = static_cast<u32>(*num);
    else if (auto bind = parse_bind(buttons); bind.has_value())
      mask = bind_to_mask(*bind);
    else {
      return fail(out, "err: buttons: names joined by + (A+ZL), a number (0x41) or -\n");
    }
  }
  platform::StickOverride sticks{};
  i64 frames = 1;
  for (std::string_view word = next_token(rest); !word.empty(); word = next_token(rest)) {
    const int stick = iequals(word, "ls") ? 0 : iequals(word, "rs") ? 1 : -1;
    if (stick >= 0) {
      const auto x = parse_i64(next_token(rest));
      const auto y = parse_i64(next_token(rest));
      if (!x || !y || *x < -kStickMax || *x > kStickMax || *y < -kStickMax || *y > kStickMax) {
        return fail(out, "err: ls/rs then x and y from -32767 to 32767\n");
      }
      (stick == 0 ? sticks.left : sticks.right) = true;
      (stick == 0 ? sticks.values.lx : sticks.values.rx) = static_cast<i32>(*x);
      (stick == 0 ? sticks.values.ly : sticks.values.ry) = static_cast<i32>(*y);
    } else if (iequals(word, "for")) {
      const auto n = parse_i64(next_token(rest));
      if (!n || *n < 0) {
        return fail(out, "err: for <frames> (0: until the next input)\n");
      }
      frames = *n;
    } else {
      return fail(out, "err: after the buttons: ls <x> <y>, rs <x> <y>, for <frames>\n");
    }
  }
  // Only the buttons: the stick direction bits come from the sticks.
  arb_->remote_buttons = mask & 0xFFFFu;
  arb_->remote_sticks = sticks;
  arb_->remote_active = true;
  input_frames_ = static_cast<u32>(frames);
  out.append("input ok\n");
  return true;
}

void RemoteController::press(u32 mask) noexcept {
  if (!arb_)
    return;
  arb_->remote_buttons = mask;
  arb_->remote_sticks = {};
  arb_->remote_active = true;
  input_frames_ = kTalkPress;
  talk_.gap = kTalkPress + kTalkGap;
}

// The script verbs that wait or change how the script runs.
bool RemoteController::run_script_verb(std::string_view cmd, std::string_view args,
                                       StringSink& out, bool& ok) noexcept {
  ok = true;
  if (iequals(cmd, "onerr")) {
    if (iequals(args, "stop") || iequals(args, "go")) {
      stop_on_error_ = iequals(args, "stop");
      out.append(stop_on_error_ ? "onerr stop\n" : "onerr go\n");
    } else {
      ok = fail(out, "err: onerr: stop (end the script at a line that fails) or go\n");
    }
    return true;
  }

  if (iequals(cmd, "wait")) {
    std::string_view rest = args;
    if (iequals(next_token(rest), "until")) {
      i32 max = remote::kUntilDefaultFrames;
      until_waited_ = 0;
      if (!remote::parse_condition(rest, until_, max)) {
        until_.kind = remote::Until::None;
        out.append("err: wait until: ");
        remote::condition_usage(out, "frames (1800 unless said)");
        ok = false;
        return true;
      }
      until_left_ = max;
      deferred_ = true;
      return true;
    }
    const auto n = parse_u64(args, 10);
    if (!n.has_value()) {
      ok = fail(out, "err: wait <frames>, or wait until <condition>\n");
    } else if (held_ && *n > 0) {
      ok = fail(out, "err: wait: the game is held, no frames pass (step lets them through)\n");
    } else {
      wait_frames_ = static_cast<u32>(*n);
      out.append("wait ok\n");
    }
    return true;
  }

  if (iequals(cmd, "pause")) {
    if (held_) {
      out.append("paused\n");
    } else {
      pause_wanted_ = true;
      pause_waiting_ = true;
      deferred_ = true;
    }
    return true;
  }

  if (iequals(cmd, "step")) {
    i64 n = 1;
    if (!args.empty()) {
      const auto v = parse_i64(args);
      if (!v || *v < 1) {
        ok = fail(out, "err: step: a number of frames\n");
        return true;
      }
      n = *v;
    }
    if (!held_)
      pause_wanted_ = true;
    steps_left_ = static_cast<i32>(n);
    stepping_ = true;
    deferred_ = true;
    return true;
  }

  if (iequals(cmd, "run")) {
    const bool tool_paused = game::frame_counter() - tool_paused_at_ <= 1;
    if (!held_ && !tool_paused) {
      out.append("running\n");
    } else {
      run_wanted_ = true;
      run_waiting_ = true;
      deferred_ = true;
    }
    return true;
  }

  if (iequals(cmd, "talk")) {
    i32 frames = remote::kUntilDefaultFrames;
    std::string_view rest = args;
    const std::string_view word = next_token(rest);
    if (!word.empty()) {
      const auto n = iequals(word, "max") ? parse_i64(next_token(rest)) : std::nullopt;
      if (!n || *n < 1) {
        ok = fail(out, "err: talk: max <frames> (1800 unless said)\n");
        return true;
      }
      frames = static_cast<i32>(*n);
    }
    game::Dialog d;
    (void)game::read_dialog(d);
    talk_ = Talk{};
    talk_.active = true;
    talk_.past_choice = d.state == game::DialogState::Choice;
    talk_.left = frames;
    deferred_ = true;
    return true;
  }

  if (iequals(cmd, "choose")) {
    const auto n = parse_i64(args);
    if (!n || *n < 0 || *n > 9) {
      ok = fail(out, "err: choose: the option, 0 for the first\n");
      return true;
    }
    game::Dialog d;
    (void)game::read_dialog(d);
    if (d.state != game::DialogState::Choice && d.state != game::DialogState::ChoiceOpening) {
      out.append("err: choose: no choice is up (dialog ");
      out.append(game::dialog_state_name(d.state));
      ok = fail(out, ")\n");
      return true;
    }
    talk_ = Talk{};
    talk_.active = true;
    talk_.choose = static_cast<i32>(*n);
    talk_.left = remote::kUntilDefaultFrames;
    deferred_ = true;
    return true;
  }

  if (iequals(cmd, "trace")) {
    if (iequals(args, "off")) {
      trace_left_ = 0;
      out.append("trace 0\n");
      return true;
    }
    const auto n = parse_i64(args);
    if (!n || *n < 1) {
      ok = fail(out, "err: trace: a number of frames, or off\n");
      return true;
    }
    trace_left_ = static_cast<i32>(*n);
    out.append("trace ");
    out.append_int(trace_left_);
    out.push_back('\n');
    return true;
  }

  return false;
}

bool RemoteController::dispatch_line(std::string_view raw, StringSink& out) noexcept {
  const auto line = trim_ascii(raw);
  if (line.empty() || line.front() == '#')
    return true;

  std::string_view args = line;
  const std::string_view cmd = next_token(args);
  args = trim_ascii(args);

  if (iequals(cmd, "status")) {
    const auto& rt = runtime_state();
    out.append("ok frames=");
    out.append_int(rt.frames_run);
    out.append(menu_system().is_open() ? " menu=open\n" : " menu=closed\n");
    return true;
  }

  if (bool ok = true; run_script_verb(cmd, args, out, ok))
    return ok;

  if (auto handled = remote::run_menu_command(cmd, args, out); handled.has_value())
    return *handled;

  if (auto handled = remote::run_debug_command(cmd, args, out); handled.has_value())
    return *handled;

  if (iequals(cmd, "input"))
    return run_input(args, out);

  if (iequals(cmd, "repeat") || iequals(cmd, "end")) {
    return fail(out, "err: repeat/end only inside a script\n");
  }

  if (iequals(cmd, "echo")) {
    out.append(args);
    out.push_back('\n');
    return true;
  }

  if (iequals(cmd, "fire")) {
    for (usize i = 0; i < kCommandCount; ++i) {
      if (iequals(kCommandMeta[i].key, args) || iequals(kCommandMeta[i].label, args)) {
        if (held_)
          fire_pending_[i] = 2;  // on the next frame let through
        else
          binds().fire(kCommandMeta[i].id, 1);
        out.append("fired ");
        out.append(kCommandMeta[i].key);
        out.push_back('\n');
        return true;
      }
    }
    return fail(out, "err: unknown command bind\n");
  }

  if (iequals(cmd, "pausetype")) {
    game::pause_list(out);
    return true;
  }

  if (iequals(cmd, "texdump")) {
    render::nvn_request_texdump();
    out.append("texdump queued\n");
    return true;
  }

  if (iequals(cmd, "event")) {
    if (args.empty()) {
      out.append(game::event_running() ? "event=running\n" : "event=idle\n");
      return true;
    }
    const bool ok = game::request_event(args);
    out.append(ok ? "event requested\n" : "err: event request failed\n");
    return ok;
  }

  if (iequals(cmd, "flag")) {
    auto gd = game::active_gamedata();
    if (!gd.has_value() || args.empty()) {
      return fail(out, "err: gamedata unavailable\n");
    }
    const usize s2 = args.find(' ');
    const std::string_view fname = (s2 == std::string_view::npos) ? args : sv_slice(args, 0, s2);
    const u32 h = parse_field_hash(fname);
    if (s2 != std::string_view::npos) {
      const std::string_view val = trim_ascii(sv_slice(args, s2 + 1));
      if (auto iv = parse_i64(val, 10); iv.has_value()) {
        (void)gd->set_bool(h, *iv != 0);
        (void)gd->poke_int(h, static_cast<i32>(*iv));
        out.append("ok\n");
        return true;
      }
    }
    if (auto b = gd->get_bool(h); b.has_value()) {
      out.append(*b ? "true\n" : "false\n");
      return true;
    }
    if (auto iv = gd->get_int(h); iv.has_value()) {
      out.append_int(*iv);
      out.push_back('\n');
      return true;
    }
    return fail(out, "err: flag not found\n");
  }

  if (iequals(cmd, "str")) {
    auto gd = game::active_gamedata();
    if (!gd.has_value() || args.empty()) {
      return fail(out, "err: gamedata unavailable\n");
    }
    const u32 h = parse_field_hash(args);
    if (auto s = gd->get_str(h); s.has_value()) {
      out.append(s->view());
      out.push_back('\n');
      return true;
    }
    return fail(out, "err: string not found\n");
  }

  for (Feature* f : feature_registry()) {
    if (f && f->on_remote(cmd, args, out))
      return true;
  }

  out.append("err: unknown command '");
  out.append(cmd);
  return fail(out, "'\n");
}

bool RemoteController::run_control_line(std::string_view line, StringSink& out,
                                        bool& ok) noexcept {
  std::string_view args = line;
  const std::string_view verb = next_token(args);
  ok = true;
  if (iequals(verb, "repeat")) {
    std::string_view rest = args;
    const bool until = iequals(next_token(rest), "until");
    if (repeat_depth_ >= kRepeatDepth) {
      ok = fail(out, "err: repeat: too deeply nested\n");
      return true;
    }
    RepeatFrame frame{cursor_, line_no_, 0, 0, until};
    if (until) {
      i32 max = remote::kUntilDefaultRounds;
      if (!remote::parse_condition(rest, repeat_conds_[repeat_depth_], max)) {
        out.append("err: repeat until: ");
        remote::condition_usage(out, "rounds (100 unless said)");
        ok = false;
        return true;
      }
      frame.left = max;
    } else {
      const auto n = parse_i64(args);
      if (!n || *n < 1) {
        ok = fail(out, "err: repeat <times>, or repeat until <condition>\n");
        return true;
      }
      frame.left = static_cast<i32>(*n);
    }
    repeats_[repeat_depth_++] = frame;
    return true;
  }
  if (iequals(verb, "end")) {
    if (repeat_depth_ == 0) {
      ok = fail(out, "err: end: no repeat to end\n");
      return true;
    }
    RepeatFrame& top = repeats_[repeat_depth_ - 1];
    if (top.until) {
      ++top.rounds;
      if (remote::condition_met(repeat_conds_[repeat_depth_ - 1])) {
        out.append("until met after ");
        out.append_int(top.rounds);
        out.append(" rounds\n");
        --repeat_depth_;
      } else if (top.rounds >= top.left) {
        out.append("err: until: not met after ");
        out.append_int(top.rounds);
        ok = fail(out, " rounds\n");
        --repeat_depth_;
      } else {
        cursor_ = top.cursor;
        line_no_ = top.line_no;
      }
    } else if (--top.left > 0) {
      cursor_ = top.cursor;
      line_no_ = top.line_no;
    } else {
      --repeat_depth_;
    }
    return true;
  }
  return false;
}

void RemoteController::append_tool_prefix(u32 line_no) noexcept {
  out_.append_int(runtime_state().frames_run);
  out_.push_back(' ');
  out_.append(tag_.view());
  if (line_no == 0) {
    out_.append(" end");
    return;
  }
  out_.push_back(' ');
  out_.append_int(line_no);
}

bool RemoteController::emit_result(u32 line_no, bool ok, std::string_view resp) noexcept {
  ok = ok && !trim_ascii(resp).starts_with("err:");
  if (!tool_mode_) {
    out_.append(resp);
    return ok;
  }
  // One "<frame> <tag> <line> ok|err <text>" per response line, continuation lines as " | ".
  bool first = true;
  std::string_view text = resp;
  while (!text.empty()) {
    const usize nl = text.find('\n');
    const std::string_view rv = trim_ascii(sv_slice(text, 0, nl));
    text = nl == std::string_view::npos ? std::string_view{} : sv_slice(text, nl + 1);
    if (rv.empty())
      continue;
    if (fs_ && out_.size() + rv.size() + 64 > out_.capacity())
      flush(*fs_, false);
    append_tool_prefix(line_no);
    if (first) {
      out_.append(ok ? " ok " : " err ");
      first = false;
    } else {
      out_.append(" | ");
    }
    out_.append(rv);
    out_.push_back('\n');
  }
  if (first) {
    append_tool_prefix(line_no);
    out_.append(ok ? " ok\n" : " err\n");
  }
  return ok;
}

void RemoteController::result(bool ok, std::string_view text) noexcept {
  if (!emit_result(line_no_, ok, text) && stop_on_error_ && running_)
    stop_now_ = true;
}

void RemoteController::trace_line() noexcept {
  FixedString<256> text;
  auto sink = text.sink();
  remote::trace_text(sink);
  if (tool_mode_) {
    append_tool_prefix(line_no_);
    out_.push_back(' ');
  }
  out_.append(text.view());
  out_.push_back('\n');
}

void RemoteController::choose_frame(i32 state, i32 cursor) noexcept {
  ++talk_.frames;
  if (talk_.gap > 0) {
    --talk_.gap;
    return;
  }
  const auto s = static_cast<game::DialogState>(state);
  if (s == game::DialogState::ChoiceOpening)
    return;
  FixedString<96> text;
  if (s != game::DialogState::Choice) {  // taken
    talk_.active = false;
    text.append("choose: took option ");
    text.append_int(talk_.choose);
    text.append(" after ");
    text.append_int(talk_.frames);
    text.append(" frames");
    result(true, text.view());
    return;
  }
  if (--talk_.left <= 0) {
    talk_.active = false;
    text.append("choose: the cursor stayed at ");
    text.append_int(cursor);
    result(false, text.view());
    return;
  }
  if (talk_.messages)  // A pressed: wait for the window to leave the choice
    return;
  if (cursor < talk_.choose) {
    press(btn::DDown);
  } else if (cursor > talk_.choose) {
    press(btn::DUp);
  } else {
    press(btn::A);
    talk_.messages = 1;
  }
}

void RemoteController::talk_frame() noexcept {
  game::Dialog d;
  (void)game::read_dialog(d);
  if (talk_.choose >= 0) {
    choose_frame(static_cast<i32>(d.state), d.cursor);
    return;
  }
  ++talk_.frames;
  if (talk_.past_choice && d.state != game::DialogState::Choice)
    talk_.past_choice = false;
  if (d.open() && !d.msg.empty() && d.msg.view() != talk_.msg.view()) {
    talk_.msg.assign(d.msg.view());
    ++talk_.messages;
  }
  const std::string_view last = talk_.msg.empty() ? std::string_view("-") : talk_.msg.view();
  FixedString<256> text;
  if (d.state == game::DialogState::Choice && !talk_.past_choice) {
    talk_.active = false;
    text.append("talk: choice at ");
    text.append(d.msg.view());
    text.append(", cursor ");
    text.append_int(d.cursor);
    text.append(", after ");
    text.append_int(talk_.frames);
    text.append(" frames and ");
    text.append_int(talk_.messages);
    text.append(" messages");
    result(true, text.view());
    return;
  }
  const bool event = game::event_running();
  talk_.quiet = d.open() || event ? 0 : talk_.quiet + 1;
  if (talk_.quiet >= kTalkQuiet) {
    talk_.active = false;
    text.append("talk: over after ");
    text.append_int(talk_.frames);
    text.append(" frames, ");
    text.append_int(talk_.messages);
    text.append(" messages, last ");
    text.append(last);
    result(true, text.view());
    return;
  }
  if (--talk_.left <= 0) {
    talk_.active = false;
    text.append("talk: still going after ");
    text.append_int(talk_.frames);
    text.append(" frames (dialog ");
    text.append(game::dialog_state_name(d.state));
    text.append(event ? ", event running), last " : ", event none), last ");
    text.append(last);
    result(false, text.view());
    return;
  }
  // A while the text types or waits; the page turning and the choices appearing need nothing.
  if (talk_.gap > 0)
    --talk_.gap;
  else if (d.state == game::DialogState::Typing || d.state == game::DialogState::Waiting)
    press(btn::A);
}

bool RemoteController::waiting(bool held) noexcept {
  FixedString<128> text;
  if (wait_frames_ > 0) {
    if (!held || stepping_)
      return true;
    // Held while it waited: no frames pass now, so it ends here rather than never.
    text.append("wait: the game was held with ");
    text.append_int(wait_frames_);
    text.append(" frames to go (step lets them through)");
    wait_frames_ = 0;
    result(false, text.view());
    text.clear();
  }
  const bool until = until_.kind != remote::Until::None;
  if ((talk_.active || until) && held && !stepping_ && script_held_) {
    // Held by this script's own pause: nothing would let the game go. A hold from frame
    // advance's buttons only pauses the wait.
    text.append(talk_.active ? (talk_.choose >= 0 ? "choose" : "talk") : "until");
    text.append(": the script holds the game (step or run lets it go)");
    talk_.active = false;
    until_.kind = remote::Until::None;
    result(false, text.view());
    text.clear();
  }
  if (talk_.active)
    return true;
  if (until_.kind != remote::Until::None) {
    const bool met = remote::condition_met(until_);
    if (!met && until_left_ > 0)
      return true;
    until_.kind = remote::Until::None;
    text.append(met ? "until met after " : "until: not met after ");
    text.append_int(until_waited_);
    text.append(" frames");
    result(met, text.view());
  }
  if (pause_waiting_) {
    if (!held)
      return true;
    pause_waiting_ = false;
    script_held_ = true;
    result(true, "paused");
  }
  if (stepping_) {
    if (steps_left_ > 0 || !held)
      return true;
    stepping_ = false;
    script_held_ = true;
    result(true, "stepped");
  }
  if (run_waiting_) {
    if (held)
      return true;
    run_waiting_ = false;
    result(true, "running");
  }
  return false;
}

bool RemoteController::load_script(platform::IFileSystem& fs) noexcept {
  auto bytes = std::span<u8>(reinterpret_cast<u8*>(script_.data()), script_.size());
  tool_mode_ = true;
  auto n = fs.read_file(kToolCmdPath, bytes);
  if (n.has_value() && *n > 0) {
    (void)fs.delete_file(kToolCmdPath);
  } else {
    tool_mode_ = false;
    n = fs.read_file(kRemoteCmdPath, bytes);
    if (!n.has_value() || *n == 0)
      return false;
    (void)fs.delete_file(kRemoteCmdPath);
  }
  script_len_ = static_cast<u32>(*n);
  cursor_ = 0;
  line_no_ = 0;
  repeat_depth_ = 0;
  wait_frames_ = 0;
  stop_on_error_ = false;
  stop_now_ = false;
  tag_.assign(tool_mode_ ? "0" : "-");
  if (!tool_mode_)
    out_.clear();
  running_ = true;
  return true;
}

void RemoteController::stop_script() noexcept {
  stop_now_ = false;
  running_ = false;
  wait_frames_ = 0;
  talk_.active = false;
  until_.kind = remote::Until::None;
  pause_waiting_ = stepping_ = run_waiting_ = false;
  if (tool_mode_) {
    append_tool_prefix(0);
    out_.append(" (onerr stop)\n");
  }
}

void RemoteController::run_lines(bool held) noexcept {
  const std::string_view script(script_.data(), script_len_);
  for (usize ran = 0; running_ && ran < kLinesPerTick && !waiting(held);) {
    if (stop_now_) {  // a wait just ended in an error
      stop_script();
      break;
    }
    if (cursor_ >= script.size()) {
      if (tool_mode_) {
        append_tool_prefix(0);  // "<frame> <tag> end"
        out_.push_back('\n');
      }
      running_ = false;
      break;
    }
    const usize nl = script.find('\n', cursor_);
    const usize end = nl == std::string_view::npos ? script.size() : nl;
    const std::string_view line = trim_ascii(sv_slice(script, cursor_, end - cursor_));
    cursor_ = static_cast<u32>(end + 1);
    if (line.empty() || line.front() == '#')
      continue;
    if (line.starts_with("id ") || line == "id") {
      tag_.assign(line.size() > 3 ? trim_ascii(sv_slice(line, 3)) : std::string_view("-"));
      continue;
    }
    ++line_no_;
    ++ran;
    FixedString<4096>& resp = g_resp;
    resp.clear();
    auto sink = resp.sink();
    bool ok = true;
    deferred_ = false;
    if (run_control_line(line, sink, ok)) {
      if (ok && resp.empty())  // repeat / end say nothing unless something went wrong or ended
        continue;
    } else {
      ok = dispatch_line(line, sink);
    }
    if (deferred_ && ok)
      continue;
    deferred_ = false;
    result(ok, resp.view());
    if (stop_now_) {
      stop_script();
      break;
    }
  }
}

void RemoteController::flush(platform::IFileSystem& fs, bool trace_only) noexcept {
  if (out_.empty())
    return;
  // A trace alone is written a buffer at a time, not a file write a frame.
  if (trace_only && trace_left_ > 0 && out_.size() < out_.capacity() - 512)
    return;
  const auto bytes = std::span<const u8>(reinterpret_cast<const u8*>(out_.c_str()), out_.size());
  if (tool_mode_) {
    // Appended as it comes, so tools/remote.py sees each line while a script waits.
    (void)fs.create_dir(kSettingsDir);
    (void)fs.create_dir(kToolRemoteDir);
    (void)platform::append_file(fs, kToolOutPath, bytes);
    out_.clear();
  } else if (!running_) {
    (void)fs.create_dir(kSettingsDir);
    (void)fs.write_file(kRemoteOutPath, bytes);
    out_.clear();
  }
}

void RemoteController::game_frame() noexcept {
  script_held_ = false;
  for (usize i = 0; i < kCommandCount; ++i) {
    if (fire_pending_[i]) {
      binds().fire(kCommandMeta[i].id, fire_pending_[i] - 1);
      fire_pending_[i] = 0;
    }
  }
  if (input_frames_ > 0 && --input_frames_ == 0 && arb_)
    arb_->clear_remote();
  if (wait_frames_ > 0)
    --wait_frames_;
  if (until_.kind != remote::Until::None) {
    --until_left_;
    ++until_waited_;
  }
  if (talk_.active)
    talk_frame();
  if (trace_left_ > 0) {
    trace_line();
    --trace_left_;
  }
}

void RemoteController::tick(platform::IFileSystem& fs, platform::InputArbitrator& arb,
                            bool held) noexcept {
  arb_ = &arb;
  fs_ = &fs;
  held_ = held;
  if (!core_settings().remote_control) {
    // What a script holds or has queued goes: its input would otherwise stay on for good.
    if (arb.remote_active)
      arb.clear_remote();
    input_frames_ = 0;
    fire_pending_ = {};
    running_ = false;
    return;
  }
  if (!held)
    game_frame();
  if (stop_now_)
    stop_script();
  const usize traced = out_.size();
  if (!running_) {
    if (poll_countdown_ > 0) {
      --poll_countdown_;
    } else {
      poll_countdown_ = 4;  // check every ~4 frames (~130ms)
      (void)load_script(fs);
    }
  }
  if (running_)
    run_lines(held);
  flush(fs, out_.size() == traced);
}

bool RemoteController::take_pause() noexcept {
  const bool wanted = pause_wanted_;
  pause_wanted_ = false;
  return wanted;
}

bool RemoteController::take_step() noexcept {
  if (steps_left_ <= 0)
    return false;
  --steps_left_;
  return true;
}

bool RemoteController::take_run() noexcept {
  const bool wanted = run_wanted_;
  run_wanted_ = false;
  return wanted;
}

void RemoteController::paused_by_tool() noexcept {
  tool_paused_at_ = game::frame_counter();
  if (!pause_wanted_)
    return;
  pause_wanted_ = false;
  if (pause_waiting_) {
    pause_waiting_ = false;
    result(true, "paused (a camera tool has the world stopped)");
  }
}

}  // namespace gz::app
