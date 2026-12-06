#pragma once

#include <string_view>

namespace gz::platform {

void log_raw(std::string_view msg) noexcept;
void log_printf(const char* fmt, ...) noexcept __attribute__((format(printf, 1, 2)));

}  // namespace gz::platform
