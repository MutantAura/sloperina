// Minimal freestanding C++23 ABI runtime support for Horizon NSO.
#include <cstddef>

#include "platform/svc.hpp"

extern "C" void __cxa_pure_virtual() {
  gz::platform::svc::output_debug_string("sloperinaGZ: pure virtual call\n", 31);
  __builtin_trap();
}

// Satisfies virtual deleting-destructor vtable slots without pulling in libstdc++;
// dynamic delete is forbidden in the freestanding NSO.
void operator delete(void*) noexcept { __builtin_trap(); }
void operator delete(void*, std::size_t) noexcept { __builtin_trap(); }

namespace std {
[[noreturn]] void __throw_out_of_range_fmt(const char*, ...) {
  gz::platform::svc::output_debug_string("sloperinaGZ: out_of_range\n", 26);
  __builtin_trap();
}
}  // namespace std
