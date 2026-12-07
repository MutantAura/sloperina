#include "app/remote.hpp"

#include <array>

#include "app/feature.hpp"
#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "core/text_formats.hpp"

namespace gz::app {

namespace {
constinit RemoteController g_remote{};

// TODO(PORT_TODO PT-08): Replace append_u32 with shared <charconv> helper in core/string.hpp.
void append_u32(FixedString<512>& out, u32 v) noexcept {
  std::array<char, 16> tmp{};
  usize n = 0;
  do {
    tmp[n++] = static_cast<char>('0' + (v % 10u));
    v /= 10u;
  } while (v > 0);
  while (n > 0)
    out.push_back(tmp[--n]);
}
}  // namespace

RemoteController& remote_controller() noexcept { return g_remote; }

bool RemoteController::dispatch_line(std::string_view raw, FixedString<512>& out) noexcept {
  const auto line = trim_ascii(raw);
  if (line.empty() || line.front() == '#')
    return true;

  const usize sp = line.find(' ');
  const std::string_view cmd = (sp == std::string_view::npos) ? line : line.substr(0, sp);
  const std::string_view args =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(line.substr(sp + 1));

  if (iequals(cmd, "status")) {
    const auto& rt = runtime_state();
    out.append("ok frames=");
    append_u32(out, rt.frames_run);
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
      // TODO(PORT_TODO PT-02): Use starts_with("id ") / starts_with("err:") and non-throwing
      // sv_slice instead of .substr() throughout remote.cpp.
      if (line_no == 0 && line.size() > 3 && line.substr(0, 3) == "id ") {
        tag.assign(trim_ascii(line.substr(3)));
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
        append_u32(hdr, frame);
        hdr.push_back(' ');
        hdr.append(tag.view());
        hdr.push_back(' ');
        append_u32(hdr, line_no);
        if (first) {
          const bool is_err = !ok || (rv.size() >= 4 && rv.substr(0, 4) == "err:");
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
        append_u32(hdr, frame);
        hdr.push_back(' ');
        hdr.append(tag.view());
        hdr.push_back(' ');
        append_u32(hdr, line_no);
        hdr.append(ok ? " ok\n" : " err\n");
        tool_out.append(hdr.view());
      }
    }
    FixedString<512> end_line{};
    append_u32(end_line, frame);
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
