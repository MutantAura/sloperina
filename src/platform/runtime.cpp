// Minimal freestanding C++23 ABI runtime support for Horizon NSO.
#include <cstddef>

#include "platform/svc.hpp"

extern "C" void __cxa_pure_virtual() {
  gz::platform::svc::output_debug_string("sloperinaGZ: pure virtual call\n", 31);
  __builtin_trap();
}

// Satisfies virtual deleting-destructor vtable slots without pulling in libstdc++;
// dynamic delete is forbidden in the freestanding NSO.
// TODO(PORT_TODO PT-01): Change interface destructors (IMemory, IFileSystem, IInput, Feature,
// SettingsVisitor, IUiCanvas) to protected non-virtual so these operator delete traps can be
// removed and global operator new/delete explicitly deleted per ARCHITECTURE.md §1.2.
void operator delete(void*) noexcept { __builtin_trap(); }
void operator delete(void*, std::size_t) noexcept { __builtin_trap(); }

// TODO(PORT_TODO PT-02): Defining symbols in namespace std is UB; remove this trap once all
// std::string_view::substr() calls are replaced with non-throwing sv_slice / starts_with.
namespace std {
[[noreturn]] void __throw_out_of_range_fmt(const char*, ...) {
  gz::platform::svc::output_debug_string("sloperinaGZ: out_of_range\n", 26);
  __builtin_trap();
}
}  // namespace std
