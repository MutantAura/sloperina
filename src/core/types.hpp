#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <type_traits>
#include <utility>

namespace gz {

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using f32 = float;
using f64 = double;
using usize = std::size_t;
using isize = std::ptrdiff_t;
using uptr = std::uintptr_t;

template <typename T, typename E>
using Result = std::expected<T, E>;

template <typename E>
constexpr auto Err(E&& err) {
  return std::unexpected<std::decay_t<E>>(std::forward<E>(err));
}

struct NonCopyable {
  constexpr NonCopyable() = default;
  NonCopyable(const NonCopyable&) = delete;
  NonCopyable& operator=(const NonCopyable&) = delete;
  NonCopyable(NonCopyable&&) = delete;
  NonCopyable& operator=(NonCopyable&&) = delete;
};

constexpr u32 kGameFps = 30;

}  // namespace gz

// TODO(PORT_TODO PT-11): GZ_TRY currently has zero call sites; adopt it or C++23
// std::expected::and_then()/transform() across game/ pointer chains instead of manual checks.
#define GZ_TRY(var, expr)                  \
  auto _gz_res_##var = (expr);             \
  if (!_gz_res_##var.has_value())          \
    return ::gz::Err(_gz_res_##var.error()); \
  auto var = std::move(*_gz_res_##var)
