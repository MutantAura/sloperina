#include "game/zstd.hpp"

#include <array>

#include "core/jump.hpp"
#include "platform/libc_imports.hpp"

extern "C" {
#include "third_party/zstd_decompress.h"
}

namespace {

constexpr gz::usize kMaxTracked = 64;
constexpr gz::usize kAlign = 16;

constinit std::array<void*, kMaxTracked> g_allocs{};
constinit gz::usize g_alloc_count = 0;
constinit gz_jump_buf_t g_jmp{};
constinit bool g_jmp_active = false;

void free_all_tracked() noexcept {
  for (gz::usize i = 0; i < g_alloc_count; ++i) {
    if (g_allocs[i]) {
      free(g_allocs[i]);
      g_allocs[i] = nullptr;
    }
  }
  g_alloc_count = 0;
}

}  // namespace

extern "C" {

[[noreturn]] void zstd_shim_fail(const char* /*why*/) {
  if (g_jmp_active)
    GZ_JUMP_BACK(g_jmp);
  __builtin_trap();
}

void* zstd_shim_alloc(std::size_t size) {
  if (size == 0)
    size = 1;
  const std::size_t rounded = (size + kAlign - 1u) & ~(kAlign - 1u);
  void* p = aligned_alloc(kAlign, rounded);
  if (!p)
    zstd_shim_fail("oom");
  if (g_alloc_count < kMaxTracked)
    g_allocs[g_alloc_count++] = p;
  return p;
}

void* zstd_shim_calloc(std::size_t count, std::size_t size) {
  const std::size_t total = count * size;
  void* p = zstd_shim_alloc(total);
  memset(p, 0, total);
  return p;
}

void zstd_shim_free(void* p) {
  if (!p)
    return;
  for (gz::usize i = 0; i < g_alloc_count; ++i) {
    if (g_allocs[i] == p) {
      g_allocs[i] = g_allocs[--g_alloc_count];
      g_allocs[g_alloc_count] = nullptr;
      break;
    }
  }
  free(p);
}

}  // extern "C"

namespace gz::game {

u8* zstd_decompress(std::span<const u8> src, usize* out_size,
                    std::span<const u8> dict) noexcept {
  if (src.empty())
    return nullptr;

  g_alloc_count = 0;
  g_jmp_active = true;
  if (GZ_JUMP_SET(g_jmp) != 0) {
    g_jmp_active = false;
    free_all_tracked();
    return nullptr;
  }

  const usize cap = ZSTD_get_decompressed_size(src.data(), src.size());
  if (cap == 0 || cap > (64u << 20)) {
    g_jmp_active = false;
    free_all_tracked();
    return nullptr;
  }

  const usize rounded = (cap + kAlign - 1u) & ~(kAlign - 1u);
  auto* dst = static_cast<u8*>(aligned_alloc(kAlign, rounded));
  if (!dst) {
    g_jmp_active = false;
    free_all_tracked();
    return nullptr;
  }

  dictionary_t* parsed_dict = nullptr;
  if (!dict.empty()) {
    parsed_dict = create_dictionary();
    parse_dictionary(parsed_dict, dict.data(), dict.size());
  }
  const usize got = dict.empty()
                        ? ZSTD_decompress(dst, cap, src.data(), src.size())
                        : ZSTD_decompress_with_dict(dst, cap, src.data(), src.size(), parsed_dict);
  if (parsed_dict)
    free_dictionary(parsed_dict);

  g_jmp_active = false;
  free_all_tracked();

  if (got == 0 || got > cap) {
    free(dst);
    return nullptr;
  }
  if (out_size)
    *out_size = got;
  return dst;
}

}  // namespace gz::game
