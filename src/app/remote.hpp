#pragma once

#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/fs.hpp"

namespace gz::app {

inline constexpr std::string_view kRemoteCmdPath = "sd:/sloperinaGZ/remote_cmd.txt";
inline constexpr std::string_view kRemoteOutPath = "sd:/sloperinaGZ/remote_out.txt";

// File-driven remote control runner with per-feature command routing.
class RemoteController {
 public:
  constexpr RemoteController() noexcept = default;

  // Execute a single command line and append output to `out`. Returns true if handled.
  bool dispatch_line(std::string_view line, StringSink& out) noexcept;
  template <usize N>
  bool dispatch_line(std::string_view line, FixedString<N>& out) noexcept {
    auto sink = out.sink();
    return dispatch_line(line, sink);
  }

  // Poll kRemoteCmdPath on SD, execute lines, write kRemoteOutPath, and delete cmd file.
  void tick(platform::IFileSystem& fs) noexcept;

 private:
  u32 wait_frames_ = 0;
  u32 poll_countdown_ = 0;
};

RemoteController& remote_controller() noexcept;

}  // namespace gz::app
