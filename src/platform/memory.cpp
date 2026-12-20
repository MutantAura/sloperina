#include "platform/memory.hpp"

#include "platform/libc_imports.hpp"

namespace gz::platform {

namespace {
constexpr uptr kNullPageEnd = 0x1000u;
constexpr u32 kMemTypeUnmapped = 0u;
constinit SafeMem g_safe_mem{};
}  // namespace

SafeMem& safe_mem() noexcept { return g_safe_mem; }

void SafeMem::begin_frame() noexcept {
  for (auto& r : cache_)
    r.size = 0;
}

bool SafeMem::is_mapped(uptr addr, usize size, MemPerms perm) noexcept {
  if (addr < kNullPageEnd || addr + size < addr)
    return false;

  Region* region = nullptr;
  for (auto& c : cache_) {
    if (c.size != 0 && addr >= c.base && addr + size <= c.end()) {
      region = &c;
      break;
    }
  }
  if (!region) {
    region = &cache_[next_slot_];
    next_slot_ = (next_slot_ + 1u) % kCacheSlots;
    const auto queried = region_at(addr);
    if (!queried) {
      region->size = 0;
      return false;
    }
    *region = *queried;
  }

  if (region->type == kMemTypeUnmapped || !region->perm.has(perm))
    return false;
  return addr + size <= region->end();
}

Result<void, MemError> SafeMem::check_access(uptr addr, usize size, MemPerms perm) noexcept {
  if (addr < kNullPageEnd)
    return Err(MemError::NullOrLow);
  if (!is_mapped(addr, size, perm))
    return Err(MemError::Unmapped);
  return {};
}

Result<void, MemError> SafeMem::read_bytes(uptr addr, std::span<u8> out) noexcept {
  if (auto r = check_access(addr, out.size(), MemPerm::Read); !r.has_value())
    return r;
  if (!out.empty())
    memcpy(out.data(), reinterpret_cast<const void*>(addr), out.size());
  return {};
}

Result<void, MemError> SafeMem::write_bytes(uptr addr, std::span<const u8> in) noexcept {
  if (auto r = check_access(addr, in.size(), MemPerm::ReadWrite); !r.has_value())
    return r;
  if (!in.empty())
    memcpy(reinterpret_cast<void*>(addr), in.data(), in.size());
  return {};
}

}  // namespace gz::platform
