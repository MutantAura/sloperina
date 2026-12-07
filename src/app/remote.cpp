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
  auto n = fs.read_file(kRemoteCmdPath, buf);
  if (!n.has_value() || *n == 0)
    return;
  (void)fs.delete_file(kRemoteCmdPath);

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
