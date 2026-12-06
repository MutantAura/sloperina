#include "platform/log.hpp"

#include <array>
#include <cstdarg>

#include "core/types.hpp"
#include "platform/libc_imports.hpp"
#include "platform/svc.hpp"

namespace gz::platform {

namespace {
constexpr std::string_view kPrefix = "sloperinaGZ: ";
}

void log_raw(std::string_view msg) noexcept {
  std::array<char, 512> buf{};
  usize pos = 0;
  for (char c : kPrefix)
    buf[pos++] = c;
  const usize avail = buf.size() - pos - 1;
  const usize n = msg.size() < avail ? msg.size() : avail;
  if (n > 0)
    memcpy(buf.data() + pos, msg.data(), n);
  pos += n;
  if (pos == 0 || buf[pos - 1] != '\n')
    buf[pos++] = '\n';
  svc::output_debug_string(buf.data(), pos);
}

void log_printf(const char* fmt, ...) noexcept {
  std::array<char, 512> buf{};
  usize pos = 0;
  for (char c : kPrefix)
    buf[pos++] = c;

  std::va_list ap;
  va_start(ap, fmt);
  const int written = vsnprintf(buf.data() + pos, buf.size() - pos - 1, fmt, ap);
  va_end(ap);

  if (written > 0) {
    const usize avail = buf.size() - pos - 2;
    pos += static_cast<usize>(written) < avail ? static_cast<usize>(written) : avail;
  }
  if (pos == 0 || buf[pos - 1] != '\n')
    buf[pos++] = '\n';
  svc::output_debug_string(buf.data(), pos);
}

}  // namespace gz::platform
