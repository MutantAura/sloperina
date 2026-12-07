#pragma once

#include <cstddef>

#include "core/types.hpp"

namespace gz::render {

struct NvnDevice;
struct NvnQueue;
struct NvnWindow;
struct NvnTexture;

using NvnAddr = u64;
using NvnHandle = u64;
using NvnGetProcFn = void* (*)(NvnDevice*, const char*);

struct NvnRegion {
  i32 x, y, z, w, h, d;
};

struct NvnRect {
  i32 x, y, w, h;
};

// Oversized opaque storage for NVN 1 / NVN 2 objects.
// TODO(PORT_TODO PT-18): Replace catch-all NvnObj with tagged NvnStorage<Tag, Size, Align>
// aliases (e.g. NvnVertexAttribState=4B, NvnVertexStreamState=8B, NvnMemoryPool, NvnCommandBuffer)
// so NVN function pointers and array strides are type-checked at compile time.
struct alignas(16) NvnObj {
  u8 bytes[0x400];
};

inline constexpr int kNvnPoolCpuUncached = 0x02;
inline constexpr int kNvnPoolCpuCached = 0x04;
inline constexpr int kNvnPoolGpuUncached = 0x10;
inline constexpr int kNvnPoolGpuCached = 0x20;
inline constexpr int kNvnSyncAllGpuComplete = 0;

inline constexpr int kNvnFmtRgba8 = 37;
inline constexpr int kNvnFmtRgba16F = 41;
inline constexpr int kNvnFmtRgbx8Srgb = 55;
inline constexpr int kNvnFmtRgba8Srgb = 56;
inline constexpr int kNvnFmtRgb10A2 = 61;

inline constexpr int kNvnSyncAlreadySignalled = 0;
inline constexpr int kNvnSyncConditionSatisfied = 1;

constexpr usize nvn_format_bpp(int fmt) noexcept {
  switch (fmt) {
    case kNvnFmtRgba8:
    case kNvnFmtRgbx8Srgb:
    case kNvnFmtRgba8Srgb:
    case kNvnFmtRgb10A2:
      return 4;
    case kNvnFmtRgba16F:
      return 8;
    default:
      return 0;
  }
}

}  // namespace gz::render
