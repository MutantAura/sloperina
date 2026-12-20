#include "platform/swkbd.hpp"

#include <array>

#include "core/binary.hpp"
#include "platform/fs.hpp"
#include "platform/got.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/time.hpp"

namespace gz::platform {

namespace {

constexpr usize kConfigMaxLengthOff = 0x3AC;
constexpr usize kArgWorkOff = 0x518;
constexpr usize kArgWorkSizeOff = 0x520;
constexpr usize kArgSize = 0x548;
constexpr usize kWorkSize = 0x1000;
constexpr usize kStringSize = 0x7D4;
constexpr u64 kFailedFastMs = 200;

using ConfigFn = void (*)(void* config);
using ConfigTextFn = void (*)(void* config, const char* utf8);
using ArgTextFn = void (*)(void* arg, const char* utf8);
using ShowFn = u32 (*)(void* string, const void* arg);
using WorkSizeFn = u64 (*)(bool dictionary);
using StringSizeFn = u64 (*)();

struct SwkbdApi {
  bool looked = false;
  bool usable = false;
  bool failed_fast = false;
  ConfigFn make_default = nullptr;
  ConfigTextFn header = nullptr;
  ConfigTextFn guide = nullptr;
  ArgTextFn initial = nullptr;
  ShowFn show = nullptr;
  WorkSizeFn work_size = nullptr;
  StringSizeFn string_size = nullptr;
};

struct SwkbdString {
  void* ptr;
  u64 size;
};

constinit SwkbdApi g_api{};
alignas(0x1000) constinit std::array<u8, kWorkSize> g_work{};
alignas(8) constinit std::array<u8, kArgSize> g_arg{};
alignas(8) constinit std::array<u8, kStringSize + 4> g_text{};

bool resolve_api() noexcept {
  if (g_api.looked)
    return g_api.usable;
  g_api.looked = true;

  const uptr sdk = sdk_module();
  if (!sdk) {
    log_printf("keyboard: sdk module not found; sloperinaGZ's own keyboard instead");
    return false;
  }

  g_api.usable =
      resolve_export(sdk, "_ZN2nn5swkbd17MakePresetDefaultEPNS0_14KeyboardConfigE",
                     g_api.make_default) &&
      resolve_export(sdk, "_ZN2nn5swkbd17SetHeaderTextUtf8EPNS0_14KeyboardConfigEPKc",
                     g_api.header) &&
      resolve_export(sdk, "_ZN2nn5swkbd16SetGuideTextUtf8EPNS0_14KeyboardConfigEPKc", g_api.guide) &&
      resolve_export(sdk, "_ZN2nn5swkbd18SetInitialTextUtf8EPNS0_15ShowKeyboardArgEPKc",
                     g_api.initial) &&
      resolve_export(sdk, "_ZN2nn5swkbd12ShowKeyboardEPNS0_6StringERKNS0_15ShowKeyboardArgE",
                     g_api.show) &&
      resolve_export(sdk, "_ZN2nn5swkbd25GetRequiredWorkBufferSizeEb", g_api.work_size) &&
      resolve_export(sdk, "_ZN2nn5swkbd27GetRequiredStringBufferSizeEv", g_api.string_size);
  if (g_api.usable && (g_api.work_size(false) > kWorkSize || g_api.string_size() > kStringSize)) {
    log_printf("keyboard: buffers %llu and %llu bytes asked for, more than kept; sloperinaGZ's own keyboard",
               static_cast<unsigned long long>(g_api.work_size(false)),
               static_cast<unsigned long long>(g_api.string_size()));
    g_api.usable = false;
  }
  if (!g_api.usable)
    log_printf("keyboard: nn::swkbd not found in the sdk; sloperinaGZ's own keyboard instead");
  return g_api.usable;
}

void decode_ascii(FixedString<64>& out, usize max_chars) noexcept {
  out.clear();
  const usize limit = (max_chars > 0 && max_chars < 63) ? max_chars : 63;
  const bool utf16 = (g_text[0] == 0 || g_text[1] == 0);
  const usize step = utf16 ? 2u : 1u;
  for (usize i = 0; i + step <= kStringSize && out.size() < limit; i += step) {
    const unsigned c = utf16 ? load_le<u16>(g_text.data() + i) : g_text[i];
    if (c == 0)
      break;
    if (utf16 ? (c >= 0xDC00u && c < 0xE000u) : ((c & 0xC0u) == 0x80u))
      continue;
    out.push_back((c >= 0x20u && c < 0x7Fu) ? static_cast<char>(c) : '_');
  }
}

}  // namespace

Result<void, SwkbdError> show_swkbd(std::string_view header, std::string_view initial,
                                    usize max_chars, FixedString<64>& out) noexcept {
  if (g_api.failed_fast || !resolve_api())
    return Err(SwkbdError::Unavailable);

  memset(g_arg.data(), 0, g_arg.size());
  memset(g_text.data(), 0, g_text.size());

  FixedString<128> hdr_cstr(header);
  FixedString<64> init_cstr(initial);

  g_api.make_default(g_arg.data());
  g_api.header(g_arg.data(), hdr_cstr.c_str());
  g_api.guide(g_arg.data(), "");

  store_le(g_arg.data() + kConfigMaxLengthOff, static_cast<i32>(max_chars));
  store_le(g_arg.data() + kArgWorkOff, reinterpret_cast<uptr>(g_work.data()));
  store_le(g_arg.data() + kArgWorkSizeOff, static_cast<u64>(kWorkSize));
  g_api.initial(g_arg.data(), init_cstr.c_str());

  SwkbdString str{g_text.data(), kStringSize};
  const u64 start = monotonic_ticks();
  const u32 result = g_api.show(&str, g_arg.data());
  const u64 ms = ticks_to_ms(monotonic_ticks() - start);

  if (result == 0) {
    decode_ascii(out, max_chars);
    log_printf("keyboard: \"%s\" (%llu ms)", out.c_str(), static_cast<unsigned long long>(ms));
    return {};
  }
  if (ms < kFailedFastMs) {
    g_api.failed_fast = true;
    log_printf("keyboard: the Switch's couldn't be shown (0x%x); sloperinaGZ's own instead",
               static_cast<unsigned>(result));
    return Err(SwkbdError::Unavailable);
  }
  log_printf("keyboard: cancelled (0x%x, %llu ms)", static_cast<unsigned>(result),
             static_cast<unsigned long long>(ms));
  return Err(SwkbdError::Cancelled);
}

}  // namespace gz::platform
