#include "platform/swkbd.hpp"

#include "app/runtime.hpp"
#include "platform/got.hpp"

namespace gz::platform {

bool show_swkbd(std::string_view /*title*/, std::string_view /*initial*/,
                FixedString<64>& /*out*/) noexcept {
  // Resolved dynamically via GOT export lookup when available; falls back to in-menu OSK.
  const auto& rt = app::runtime_state();
  if (!rt.main_base)
    return false;
  void* fn = got_export(rt.main_base, "_ZN2nn5swkbd12ShowKeyboardEPNS0_6StringEmRKNS0_15ShowKeyboardArgE");
  if (!fn)
    return false;
  // On Switch 2 / emulator without swkbd applet support, caller falls back to app::ui::OskState.
  return false;
}

}  // namespace gz::platform
