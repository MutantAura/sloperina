#pragma once

#include <string_view>
#include <type_traits>

#include "core/types.hpp"

namespace gz::platform {

enum class GotError : u8 {
  ImportNotFound,
  ReadOnlyGot,
  UnboundNoFallback,
  Other,
};

// Find the GOT slot for an imported symbol in `module` (via MOD0 -> .dynamic -> .rela/.rela.plt).
uptr* got_slot(uptr module_base, std::string_view symbol_name) noexcept;

// Untyped low-level GOT hooker. Returns nullptr on success or an error message.
const char* got_hook(uptr module_base, std::string_view symbol_name, void* replacement,
                     void* fallback_fn, void** out_next) noexcept;

// Typed GOT hooker: verifies replacement, fallback, and returned trampoline share exact signature Fn.
template <typename Fn>
  requires(std::is_pointer_v<Fn> && std::is_function_v<std::remove_pointer_t<Fn>>)
Result<Fn, const char*> got_hook(uptr module_base, std::string_view symbol_name, Fn replacement,
                                 Fn fallback = nullptr) noexcept {
  void* next = nullptr;
  const char* err = got_hook(module_base, symbol_name, reinterpret_cast<void*>(replacement),
                             reinterpret_cast<void*>(fallback), &next);
  if (err)
    return Err(err);
  return reinterpret_cast<Fn>(next);
}

// Look up an exported symbol in `module_base` via MOD0 -> .dynamic -> .dynsym.
void* got_export(uptr module_base, std::string_view symbol_name) noexcept;

// Find the base address of the Horizon module containing code address `addr`.
uptr got_module_of(uptr addr) noexcept;

}  // namespace gz::platform
