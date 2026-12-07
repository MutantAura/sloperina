#pragma once

#include <string_view>

#include "core/types.hpp"

namespace gz::platform {

// Find the GOT slot for an imported symbol in `module` (via MOD0 -> .dynamic -> .rela/.rela.plt).
uptr* got_slot(uptr module_base, std::string_view symbol_name) noexcept;

// Replace `symbol_name`'s GOT slot in `module_base` with `replacement`.
// Stores the previous target (another module's hook if already bound outside `module_base`,
// otherwise `fallback_fn`) in `*out_next`. Returns nullptr on success or an error message.
// TODO(PORT_TODO PT-15): Template got_hook<Fn>() returning Result<Fn, GotError> so replacement,
// fallback, and trampoline signatures are verified at compile time instead of void*.
const char* got_hook(uptr module_base, std::string_view symbol_name, void* replacement,
                     void* fallback_fn, void** out_next) noexcept;

// Look up an exported symbol in `module_base` via MOD0 -> .dynamic -> .dynsym.
void* got_export(uptr module_base, std::string_view symbol_name) noexcept;

// Find the base address of the Horizon module containing code address `addr`.
uptr got_module_of(uptr addr) noexcept;

}  // namespace gz::platform
