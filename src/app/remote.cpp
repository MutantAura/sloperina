#include "app/remote.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "core/text_formats.hpp"
#include "game/events.hpp"
#include "game/gamedata.hpp"
#include "game/pause_mgr.hpp"
#include "render/nvn_hook.hpp"

namespace gz::app {

namespace {
constinit RemoteController g_remote{};
}  // namespace

RemoteController& remote_controller() noexcept { return g_remote; }

bool RemoteController::dispatch_line(std::string_view raw, StringSink& out) noexcept {
  const auto line = trim_ascii(raw);
  if (line.empty() || line.front() == '#')
    return true;

  const usize sp = line.find(' ');
  const std::string_view cmd = (sp == std::string_view::npos) ? line : sv_slice(line, 0, sp);
  const std::string_view args =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(sv_slice(line, sp + 1));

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
    const u32 h = (fname.starts_with("0x") || fname.starts_with("0X"))
                      ? static_cast<u32>(parse_u64(fname, 16).value_or(0))
                      : murmur3(fname);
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
    const u32 h = (args.starts_with("0x") || args.starts_with("0X"))
                      ? static_cast<u32>(parse_u64(args, 16).value_or(0))
                      : murmur3(args);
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

void RemoteController::tick(platform::IFileSystem& fs) noexcept {
  if (!core_settings().remote_control)
    return;
  if (wait_frames_ > 0) {
    --wait_frames_;
    return;
  }
  if (poll_countdown_ > 0) {
    --poll_countdown_;
    return;
  }
  poll_countdown_ = 4;  // check every ~4 frames (~130ms)

  std::array<u8, 1024> buf{};
  constexpr std::string_view kToolRemoteDir = "sd:/sloperinaGZ/remote";
  constexpr std::string_view kToolCmdPath = "sd:/sloperinaGZ/remote/cmd.txt";
  constexpr std::string_view kToolOutPath = "sd:/sloperinaGZ/remote/out.txt";

  bool tool_mode = false;
  auto n = fs.read_file(kToolCmdPath, buf);
  if (n.has_value() && *n > 0) {
    tool_mode = true;
    (void)fs.delete_file(kToolCmdPath);
  } else {
    n = fs.read_file(kRemoteCmdPath, buf);
    if (!n.has_value() || *n == 0)
      return;
    (void)fs.delete_file(kRemoteCmdPath);
  }

  const u32 frame = runtime_state().frames_run;
  if (tool_mode) {
    FixedString<24> tag{};
    tag.assign("0");
    FixedString<2048> tool_out{};
    LineTokenizer tok(std::string_view(reinterpret_cast<const char*>(buf.data()), *n));
    u32 line_no = 0;
    while (auto raw_line = tok.next()) {
      const auto line = trim_ascii(*raw_line);
      if (line.empty() || line.front() == '#')
        continue;
      if (line_no == 0 && line.starts_with("id ")) {
        tag.assign(trim_ascii(sv_slice(line, 3)));
        continue;
      }
      ++line_no;
      FixedString<512> resp{};
      const bool ok = dispatch_line(line, resp);
      // Emit each line of resp prefixed with "<frame> <tag> <line_no> ok|err ".
      LineTokenizer rtok(resp.view());
      bool first = true;
      while (auto rl = rtok.next()) {
        const auto rv = trim_ascii(*rl);
        if (rv.empty())
          continue;
        FixedString<512> hdr{};
        hdr.append_int(frame);
        hdr.push_back(' ');
        hdr.append(tag.view());
        hdr.push_back(' ');
        hdr.append_int(line_no);
        if (first) {
          const bool is_err = !ok || rv.starts_with("err:");
          hdr.append(is_err ? " err " : " ok ");
          first = false;
        } else {
          hdr.append(" | ");
        }
        tool_out.append(hdr.view());
        tool_out.append(rv);
        tool_out.push_back('\n');
      }
      if (first) {
        FixedString<512> hdr{};
        hdr.append_int(frame);
        hdr.push_back(' ');
        hdr.append(tag.view());
        hdr.push_back(' ');
        hdr.append_int(line_no);
        hdr.append(ok ? " ok\n" : " err\n");
        tool_out.append(hdr.view());
      }
    }
    FixedString<512> end_line{};
    end_line.append_int(frame);
    end_line.push_back(' ');
    end_line.append(tag.view());
    end_line.append(" end\n");
    tool_out.append(end_line.view());

    (void)fs.create_dir(kSettingsDir);
    (void)fs.create_dir(kToolRemoteDir);
    (void)fs.write_file(
        kToolOutPath,
        std::span<const u8>(reinterpret_cast<const u8*>(tool_out.c_str()), tool_out.size()));
    return;
  }

  FixedString<512> out;
  LineTokenizer tok(std::string_view(reinterpret_cast<const char*>(buf.data()), *n));
  while (auto line = tok.next())
    (void)dispatch_line(*line, out);

  if (!out.empty()) {
    (void)fs.create_dir(kSettingsDir);
    (void)fs.write_file(
        kRemoteOutPath,
        std::span<const u8>(reinterpret_cast<const u8*>(out.c_str()), out.size()));
  }
}

}  // namespace gz::app
