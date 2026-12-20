#include "platform/log.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>

#include "core/alloc.hpp"
#include "core/string.hpp"
#include "core/types.hpp"
#include "platform/libc_imports.hpp"
#include "platform/svc.hpp"
#include "platform/time.hpp"

namespace gz::platform {

namespace {

constexpr std::string_view kPrefix = "sloperinaGZ: ";

constinit std::array<FixedString<kLogLineLen>, kLogLines> g_ring{};
constinit usize g_ring_head = 0;

constinit std::array<char, kLogPendingCap> g_pending{};
constinit usize g_pending_len = 0;
constinit std::atomic_flag g_lock{};
constinit u32 (*g_frame_counter)() noexcept = nullptr;

// Holds the lock on the ring and the pending text until the returned guard leaves scope.
[[nodiscard]] auto locked() noexcept {
  while (g_lock.test_and_set(std::memory_order_acquire)) {
  }
  return ScopeExit([]() noexcept { g_lock.clear(std::memory_order_release); });
}

void pending_add(std::string_view text) noexcept {
  const auto guard = locked();
  const u64 ms = monotonic_ms();
  const u32 frame = g_frame_counter ? g_frame_counter() : 0u;
  FixedString<40> stamp;
  stamp.cat('[', Pad{static_cast<u32>(ms / 1000ull), 5}, '.', Pad{static_cast<u32>(ms % 1000ull), 3, '0'},
            " f", frame, "] ");
  if (g_pending_len + stamp.size() + text.size() + 1 >= g_pending.size())
    return;
  char* at = g_pending.data() + g_pending_len;
  at = std::ranges::copy(stamp.view(), at).out;
  at = std::ranges::copy(text, at).out;
  *at++ = '\n';
  g_pending_len = static_cast<usize>(at - g_pending.data());
}

}  // namespace

void log_set_frame_counter(u32 (*provider)() noexcept) noexcept { g_frame_counter = provider; }

void log_raw(std::string_view msg) noexcept {
  FixedString<160> line;
  line.cat(kPrefix, cstr_view(msg.data(), msg.size()));
  svc::output_debug_string(line.c_str(), line.size());
}

void log_printf(const char* fmt, ...) noexcept {
  FixedString<256> line(kPrefix);
  auto sink = line.sink();

  std::va_list ap;
  va_start(ap, fmt);
  const usize wrote = sink.append_vprintf(fmt, ap);
  va_end(ap);
  if (wrote == 0)
    return;

  svc::output_debug_string(line.c_str(), line.size());
  const std::string_view msg = sv_slice(line.view(), kPrefix.size());

  // the menu's copy (without the prefix), cut to a line
  {
    const auto guard = locked();
    g_ring_head = (g_ring_head + 1) % kLogLines;
    g_ring[g_ring_head].assign(cstr_view(msg.data(), msg.size()));
  }

  pending_add(msg);
}

std::string_view log_line(usize index) noexcept {
  if (index >= kLogLines)
    return {};
  return g_ring[(g_ring_head + kLogLines - index) % kLogLines];
}

usize log_take_pending(std::span<char> out) noexcept {
  if (out.empty())
    return 0;
  const auto guard = locked();
  const usize taken = std::min(g_pending_len, out.size());
  const auto pending = std::span(g_pending).first(g_pending_len);
  std::ranges::copy(pending.first(taken), out.begin());
  std::ranges::copy(pending.subspan(taken), g_pending.begin());
  g_pending_len -= taken;
  return taken;
}

}  // namespace gz::platform
