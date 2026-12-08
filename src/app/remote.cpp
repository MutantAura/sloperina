#include "app/remote.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/pause_mgr.hpp"
#include "platform/input.hpp"
#include "render/nvn_hook.hpp"

namespace gz::app {

namespace {

constinit RemoteController g_remote{};

constexpr i32 kStickMax = 32767;

// A GameData field given by name (hashed) or as "0x..." hex.
u32 parse_field_hash(std::string_view name) noexcept {
  if (name.starts_with("0x") || name.starts_with("0X"))
    return static_cast<u32>(parse_u64(name, 16).value_or(0));
  return murmur3(name);
}

}  // namespace

RemoteController& remote_controller() noexcept { return g_remote; }

bool remote_toggle_flag(std::string_view name, std::string_view args, bool& flag,
                        StringSink& out) noexcept {
  const auto next = remote_toggle(args, flag);
  if (!next.has_value()) {
    out.append("err: ");
    out.append(name);
    out.append(" [on|off]\n");
    return false;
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
    out.append("err: input unavailable\n");
    return false;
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
    out.append("err: input <buttons|-|off> [ls x y] [rs x y] [for frames]\n");
    return false;
  }
  if (buttons != "-" && !iequals(buttons, "none")) {
    if (auto num = parse_u64(buttons, 0); num.has_value())
      mask = static_cast<u32>(*num);
    else if (auto bind = parse_bind(buttons); bind.has_value())
      mask = bind_to_mask(*bind);
    else {
      out.append("err: buttons: names joined by + (A+ZL), a number (0x41) or -\n");
      return false;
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
        out.append("err: ls/rs then x and y from -32767 to 32767\n");
        return false;
      }
      (stick == 0 ? sticks.left : sticks.right) = true;
      (stick == 0 ? sticks.values.lx : sticks.values.rx) = static_cast<i32>(*x);
      (stick == 0 ? sticks.values.ly : sticks.values.ry) = static_cast<i32>(*y);
    } else if (iequals(word, "for")) {
      const auto n = parse_i64(next_token(rest));
      if (!n || *n < 0) {
        out.append("err: for <frames> (0: until the next input)\n");
        return false;
      }
      frames = *n;
    } else {
      out.append("err: after the buttons: ls <x> <y>, rs <x> <y>, for <frames>\n");
      return false;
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

bool RemoteController::dispatch_line(std::string_view raw, StringSink& out) noexcept {
  const auto line = trim_ascii(raw);
  if (line.empty() || line.front() == '#')
    return true;

  std::string_view args = line;
  const std::string_view cmd = next_token(args);

  if (iequals(cmd, "status")) {
    const auto& rt = runtime_state();
    out.append("ok frames=");
    out.append_int(rt.frames_run);
    out.append(menu_system().is_open() ? " menu=open\n" : " menu=closed\n");
    return true;
  }

  if (iequals(cmd, "menu")) {
    if (iequals(args, "open"))
      menu_system().set_open(true);
    else if (iequals(args, "close"))
      menu_system().set_open(false);
    else
      menu_system().toggle_open();
    out.append(menu_system().is_open() ? "menu=open\n" : "menu=closed\n");
    return true;
  }

  if (iequals(cmd, "wait")) {
    if (auto n = parse_u64(args, 10); n.has_value()) {
      wait_frames_ = static_cast<u32>(*n);
      out.append("wait ok\n");
      return true;
    }
    out.append("err: wait <frames>\n");
    return false;
  }

  if (iequals(cmd, "input"))
    return run_input(args, out);

  if (iequals(cmd, "repeat") || iequals(cmd, "end")) {
    out.append("err: repeat/end only inside a script\n");
    return false;
  }

  if (iequals(cmd, "echo")) {
    out.append(args);
    out.push_back('\n');
    return true;
  }

  if (iequals(cmd, "fire")) {
    for (usize i = 0; i < kCommandCount; ++i) {
      if (iequals(kCommandMeta[i].key, args) || iequals(kCommandMeta[i].label, args)) {
        binds().fire(kCommandMeta[i].id, 1);
        out.append("fired ");
        out.append(kCommandMeta[i].key);
        out.push_back('\n');
        return true;
      }
    }
    out.append("err: unknown command bind\n");
    return false;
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
      out.append("err: gamedata unavailable\n");
      return false;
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
    out.append("err: flag not found\n");
    return false;
  }

  if (iequals(cmd, "str")) {
    auto gd = game::active_gamedata();
    if (!gd.has_value() || args.empty()) {
      out.append("err: gamedata unavailable\n");
      return false;
    }
    const u32 h = parse_field_hash(args);
    if (auto s = gd->get_str(h); s.has_value()) {
      out.append(s->view());
      out.push_back('\n');
      return true;
    }
    out.append("err: string not found\n");
    return false;
  }

  for (Feature* f : feature_registry()) {
    if (f && f->on_remote(cmd, args, out))
      return true;
  }

  out.append("err: unknown command '");
  out.append(cmd);
  out.append("'\n");
  return false;
}

bool RemoteController::run_control_line(std::string_view line, StringSink& out,
                                        bool& ok) noexcept {
  std::string_view args = line;
  const std::string_view verb = next_token(args);
  if (iequals(verb, "repeat")) {
    const auto n = parse_i64(args);
    if (!n || *n < 1) {
      out.append("err: repeat <times>\n");
      ok = false;
    } else if (repeat_depth_ >= kRepeatDepth) {
      out.append("err: repeat: too deeply nested\n");
      ok = false;
    } else {
      repeats_[repeat_depth_++] = {cursor_, line_no_, static_cast<i32>(*n)};
      ok = true;
    }
    return true;
  }
  if (iequals(verb, "end")) {
    if (repeat_depth_ == 0) {
      out.append("err: end: no repeat to end\n");
      ok = false;
      return true;
    }
    RepeatFrame& top = repeats_[repeat_depth_ - 1];
    if (--top.left > 0) {
      cursor_ = top.cursor;
      line_no_ = top.line_no;
    } else {
      --repeat_depth_;
    }
    ok = true;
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

void RemoteController::emit_result(u32 line_no, bool ok, std::string_view resp) noexcept {
  if (!tool_mode_) {
    out_.append(resp);
    return;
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
    append_tool_prefix(line_no);
    if (first) {
      out_.append((!ok || rv.starts_with("err:")) ? " err " : " ok ");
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
  tag_.assign(tool_mode_ ? "0" : "-");
  out_.clear();
  running_ = true;
  return true;
}

void RemoteController::run_lines(platform::IFileSystem& fs) noexcept {
  const std::string_view script(script_.data(), script_len_);
  for (usize ran = 0; running_ && wait_frames_ == 0 && ran < kLinesPerTick;) {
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
    if (tool_mode_ && line_no_ == 0 && line.starts_with("id ")) {
      tag_.assign(trim_ascii(sv_slice(line, 3)));
      continue;
    }
    ++line_no_;
    ++ran;
    FixedString<512> resp{};
    auto sink = resp.sink();
    bool ok = true;
    if (!run_control_line(line, sink, ok))
      ok = dispatch_line(line, sink);
    emit_result(line_no_, ok, resp.view());
  }
  flush(fs);
}

void RemoteController::flush(platform::IFileSystem& fs) noexcept {
  if (out_.empty())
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

void RemoteController::tick(platform::IFileSystem& fs, platform::InputArbitrator& arb) noexcept {
  arb_ = &arb;
  if (input_frames_ > 0 && --input_frames_ == 0)
    arb.clear_remote();
  if (!core_settings().remote_control) {
    if (arb.remote_active)
      arb.clear_remote();
    running_ = false;
    return;
  }
  // "wait <n>" resumes the script n frames after the frame that ran it.
  if (wait_frames_ > 0 && --wait_frames_ > 0)
    return;
  if (!running_) {
    if (poll_countdown_ > 0) {
      --poll_countdown_;
      return;
    }
    poll_countdown_ = 4;  // check every ~4 frames (~130ms)
    if (!load_script(fs))
      return;
  }
  run_lines(fs);
}

}  // namespace gz::app
