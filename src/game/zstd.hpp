#pragma once

#include <span>

#include "core/alloc.hpp"
#include "core/types.hpp"

struct dictionary_s;

namespace gz::game {

// Returns the frame's decompressed content size from its Zstd header, or 0 if unknown/invalid.
usize zstd_content_size(std::span<const u8> src) noexcept;

// Returns the dictionary ID requested by a Zstd frame header, or 0 if none.
u32 zstd_frame_dict_id(std::span<const u8> src) noexcept;

// Move-only RAII wrapper around a parsed Zstd dictionary (.zsdic).
class ZstdDict {
 public:
  constexpr ZstdDict() noexcept = default;
  explicit ZstdDict(dictionary_s* raw) noexcept : dict_(raw) {}
  ZstdDict(const ZstdDict&) = delete;
  ZstdDict& operator=(const ZstdDict&) = delete;

  ZstdDict(ZstdDict&& o) noexcept : dict_(o.dict_) { o.dict_ = nullptr; }
  ZstdDict& operator=(ZstdDict&& o) noexcept {
    if (this != &o) {
      reset();
      dict_ = o.dict_;
      o.dict_ = nullptr;
    }
    return *this;
  }
  ~ZstdDict() noexcept { reset(); }

  static ZstdDict load(std::span<const u8> data) noexcept;

  explicit operator bool() const noexcept { return dict_ != nullptr; }
  dictionary_s* raw() const noexcept { return dict_; }
  void reset() noexcept;

 private:
  dictionary_s* dict_ = nullptr;
};

// Decompresses a Zstandard frame using a pre-parsed ZstdDict (or nullptr for no dictionary).
GameBuf zstd_decompress(std::span<const u8> src, const ZstdDict* dict) noexcept;

// Convenience overload accepting raw dictionary bytes (parses & frees automatically).
GameBuf zstd_decompress(std::span<const u8> src, std::span<const u8> dict = {}) noexcept;

// Move-only RAII incremental Zstd frame stream for large RomFS archives.
class ZstdStream {
 public:
  using ReadFn = usize (*)(void* user, u64 at, u8* buf, usize n) noexcept;
  using SinkFn = bool (*)(void* user, u64 at, std::span<const u8> data) noexcept;

  enum class StepResult : i8 {
    Error = -1,
    Done = 0,
    More = 1,
  };

  constexpr ZstdStream() noexcept = default;
  ZstdStream(const ZstdStream&) = delete;
  ZstdStream& operator=(const ZstdStream&) = delete;
  ZstdStream(ZstdStream&& o) noexcept;
  ZstdStream& operator=(ZstdStream&& o) noexcept;
  ~ZstdStream() noexcept { reset(); }

  static ZstdStream open(ReadFn read, void* user, usize total_compressed_hint = 0) noexcept;

  explicit operator bool() const noexcept { return static_cast<bool>(decoded_); }
  StepResult step(usize budget, SinkFn sink, void* user) noexcept;
  void reset() noexcept;

 private:
  GameBuf decoded_{};
  usize cursor_ = 0;
  bool done_ = false;
};

}  // namespace gz::game
