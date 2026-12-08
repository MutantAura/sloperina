#pragma once

#include <array>
#include <optional>
#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::platform {
struct InputArbitrator;
}

namespace gz::app {

// Direct protocol: every line of remote_cmd.txt runs, results overwrite remote_out.txt.
inline constexpr std::string_view kRemoteCmdPath = "sd:/sloperinaGZ/remote_cmd.txt";
inline constexpr std::string_view kRemoteOutPath = "sd:/sloperinaGZ/remote_out.txt";
// tools/remote.py protocol: "id <tag>" then lines; results are appended to out.txt as
// "<frame> <tag> <line> ok|err <text>" with "<frame> <tag> end" once the script is done.
inline constexpr std::string_view kToolRemoteDir = "sd:/sloperinaGZ/remote";
inline constexpr std::string_view kToolCmdPath = "sd:/sloperinaGZ/remote/cmd.txt";
inline constexpr std::string_view kToolOutPath = "sd:/sloperinaGZ/remote/out.txt";

// The new state for an on/off feature verb: "on"/"1" -> true, "off"/"0" -> false, "" -> toggled;
// nullopt for anything else.
constexpr std::optional<bool> remote_toggle(std::string_view args, bool current) noexcept {
  args = trim_ascii(args);
  if (args.empty())
    return !current;
  if (iequals(args, "on") || args == "1")
    return true;
  if (iequals(args, "off") || args == "0")
    return false;
  return std::nullopt;
}

// Applies remote_toggle() to `flag` and reports "<name>=on|off" (or a usage error). Returns
// whether `flag` changed.
bool remote_toggle_flag(std::string_view name, std::string_view args, bool& flag,
                        StringSink& out) noexcept;

// File-driven remote control script runner with per-feature command routing.
//
// A script is kept between frames: "wait <frames>" yields the rest of the script to later frames,
// and "repeat <n>" ... "end" blocks loop. At most kLinesPerTick lines run per frame so a long script
// never stalls the game.
class RemoteController {
 public:
  static constexpr usize kScriptMax = 8192;
  static constexpr usize kRepeatDepth = 4;
  static constexpr usize kLinesPerTick = 64;

  constexpr RemoteController() noexcept = default;

  // Execute a single command line and append output to `out`. Returns true if handled.
  bool dispatch_line(std::string_view line, StringSink& out) noexcept;
  template <usize N>
  bool dispatch_line(std::string_view line, FixedString<N>& out) noexcept {
    auto sink = out.sink();
    return dispatch_line(line, sink);
  }

  // Runs the current script (or polls for a new one), and expires "input ... for <n>" injection.
  void tick(platform::IFileSystem& fs, platform::InputArbitrator& arb) noexcept;

  bool running() const noexcept { return running_; }

 private:
  struct RepeatFrame {
    u32 cursor = 0;
    u32 line_no = 0;
    i32 left = 0;
  };

  bool load_script(platform::IFileSystem& fs) noexcept;
  void run_lines(platform::IFileSystem& fs) noexcept;
  // Handles "repeat" / "end"; returns false for any other line.
  bool run_control_line(std::string_view line, StringSink& out, bool& ok) noexcept;
  bool run_input(std::string_view args, StringSink& out) noexcept;
  void emit_result(u32 line_no, bool ok, std::string_view resp) noexcept;
  // "<frame> <tag> <line_no>", or "<frame> <tag> end" for line_no 0.
  void append_tool_prefix(u32 line_no) noexcept;
  void flush(platform::IFileSystem& fs) noexcept;

  std::array<char, kScriptMax> script_{};
  u32 script_len_ = 0;
  u32 cursor_ = 0;
  u32 line_no_ = 0;
  bool running_ = false;
  bool tool_mode_ = false;
  FixedString<24> tag_{};
  std::array<RepeatFrame, kRepeatDepth> repeats_{};
  u32 repeat_depth_ = 0;

  u32 wait_frames_ = 0;
  u32 poll_countdown_ = 0;
  u32 input_frames_ = 0;  // > 0: frames the scripted input still lasts; 0: until changed
  platform::InputArbitrator* arb_ = nullptr;

  FixedString<4096> out_{};
};

RemoteController& remote_controller() noexcept;

}  // namespace gz::app
