#include "game/zstd.hpp"

#include <array>

#include "core/jump.hpp"
#include "platform/libc_imports.hpp"

extern "C" {
#include "third_party/zstd_decompress.h"
}

namespace {

constexpr gz::usize kMaxTracked = 256;
constexpr gz::usize kAlign = 16;
constexpr gz::u32 kZstdFrameMagic = 0xFD2FB528u;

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

usize zstd_content_size(std::span<const u8> src) noexcept {
  if (src.size() < 6)
    return 0;
  const u32 magic = static_cast<u32>(src[0]) | (static_cast<u32>(src[1]) << 8) |
                    (static_cast<u32>(src[2]) << 16) | (static_cast<u32>(src[3]) << 24);
  if (magic != kZstdFrameMagic)
    return 0;
  g_alloc_count = 0;
  g_jmp_active = true;
  if (GZ_JUMP_SET(g_jmp) != 0) {
    g_jmp_active = false;
    free_all_tracked();
    return 0;
  }
  const usize n = ZSTD_get_decompressed_size(src.data(), src.size());
  g_jmp_active = false;
  free_all_tracked();
  return (n == static_cast<usize>(-1)) ? 0 : n;
}

u32 zstd_frame_dict_id(std::span<const u8> src) noexcept {
  if (src.size() < 5)
    return 0;
  const u32 magic = static_cast<u32>(src[0]) | (static_cast<u32>(src[1]) << 8) |
                    (static_cast<u32>(src[2]) << 16) | (static_cast<u32>(src[3]) << 24);
  if (magic != kZstdFrameMagic)
    return 0;
  const u8 desc = src[4];
  constexpr std::array<usize, 4> kIdBytes = {0, 1, 2, 4};
  const usize n = kIdBytes[desc & 3u];
  const usize at = 5u + ((desc & 0x20u) ? 0u : 1u);
  if (n == 0 || at + n > src.size())
    return 0;
  u32 id = 0;
  for (usize i = 0; i < n; ++i)
    id |= static_cast<u32>(src[at + i]) << (8u * i);
  return id;
}

ZstdDict ZstdDict::load(std::span<const u8> data) noexcept {
  if (data.empty())
    return {};
  g_alloc_count = 0;
  g_jmp_active = true;
  if (GZ_JUMP_SET(g_jmp) != 0) {
    g_jmp_active = false;
    free_all_tracked();
    return {};
  }
  dictionary_t* d = create_dictionary();
  parse_dictionary(d, data.data(), data.size());
  g_jmp_active = false;
  g_alloc_count = 0;  // dictionary owns its internal allocations now
  return ZstdDict(d);
}

void ZstdDict::reset() noexcept {
  if (dict_) {
    free_dictionary(dict_);
    dict_ = nullptr;
  }
}

GameBuf zstd_decompress(std::span<const u8> src, const ZstdDict* dict) noexcept {
  if (src.empty())
    return {};

  g_alloc_count = 0;
  g_jmp_active = true;
  if (GZ_JUMP_SET(g_jmp) != 0) {
    g_jmp_active = false;
    free_all_tracked();
    return {};
  }

  const usize cap = ZSTD_get_decompressed_size(src.data(), src.size());
  if (cap == 0 || cap == static_cast<usize>(-1) || cap > (64u << 20)) {
    g_jmp_active = false;
    free_all_tracked();
    return {};
  }

  GameBuf dst = GameBuf::alloc(cap, kAlign);
  if (!dst) {
    g_jmp_active = false;
    free_all_tracked();
    return {};
  }

  const usize written =
      (dict && *dict) ? ZSTD_decompress_with_dict(dst.data(), cap, src.data(), src.size(), dict->raw())
                      : ZSTD_decompress(dst.data(), cap, src.data(), src.size());
  g_jmp_active = false;
  free_all_tracked();
  if (written == 0)
    return {};
  return dst;
}

GameBuf zstd_decompress(std::span<const u8> src, std::span<const u8> dict) noexcept {
  if (dict.empty())
    return zstd_decompress(src, static_cast<const ZstdDict*>(nullptr));
  ZstdDict parsed = ZstdDict::load(dict);
  if (!parsed)
    return {};
  return zstd_decompress(src, &parsed);
}

ZstdStream::ZstdStream(ZstdStream&& o) noexcept
    : decoded_(std::move(o.decoded_)), cursor_(o.cursor_), done_(o.done_) {
  o.cursor_ = 0;
  o.done_ = true;
}

ZstdStream& ZstdStream::operator=(ZstdStream&& o) noexcept {
  if (this != &o) {
    reset();
    decoded_ = std::move(o.decoded_);
    cursor_ = o.cursor_;
    done_ = o.done_;
    o.cursor_ = 0;
    o.done_ = true;
  }
  return *this;
}

void ZstdStream::reset() noexcept {
  decoded_.reset();
  cursor_ = 0;
  done_ = true;
}

ZstdStream ZstdStream::open(ReadFn read, void* user, usize total_compressed_hint) noexcept {
  if (!read || total_compressed_hint == 0 || total_compressed_hint > (32u << 20))
    return {};
  GameBuf comp = GameBuf::alloc(total_compressed_hint, kAlign);
  if (!comp)
    return {};
  usize got = 0;
  while (got < total_compressed_hint) {
    const usize n = read(user, got, comp.data() + got, total_compressed_hint - got);
    if (n == 0)
      break;
    got += n;
  }
  if (got == 0)
    return {};
  ZstdStream s;
  s.decoded_ = zstd_decompress(comp.span().subspan(0, got));
  s.cursor_ = 0;
  s.done_ = !s.decoded_;
  return s;
}

ZstdStream::StepResult ZstdStream::step(usize budget, SinkFn sink, void* user) noexcept {
  if (!decoded_ || !sink)
    return StepResult::Error;
  if (done_ || cursor_ >= decoded_.size()) {
    done_ = true;
    return StepResult::Done;
  }
  const usize rem = decoded_.size() - cursor_;
  const usize n = (budget > 0 && budget < rem) ? budget : rem;
  const bool keep_going = sink(user, cursor_, decoded_.span().subspan(cursor_, n));
  cursor_ += n;
  if (!keep_going || cursor_ >= decoded_.size()) {
    done_ = true;
    return StepResult::Done;
  }
  return StepResult::More;
}

}  // namespace gz::game
