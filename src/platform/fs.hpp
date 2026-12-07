#pragma once

#include <span>
#include <string_view>

#include "core/types.hpp"

namespace gz::platform {

enum class FsError : u8 {
  NotMounted,
  InvalidPath,
  NotFound,
  IoError,
  BufferTooSmall,
};

// Abstract filesystem interface (implemented by SdFs on Switch 2 and FakeFileSystem on host).
class IFileSystem {
 public:
  // TODO(PORT_TODO PT-01): Make destructor protected & non-virtual (never deleted via IFileSystem*).
  virtual ~IFileSystem() = default;
  virtual bool mount() noexcept = 0;
  virtual bool is_mounted() const noexcept = 0;
  virtual Result<void, FsError> create_dir(std::string_view path) noexcept = 0;
  virtual Result<usize, FsError> read_file(std::string_view path, std::span<u8> out) noexcept = 0;
  virtual Result<void, FsError> write_file(std::string_view path, std::span<const u8> data) noexcept = 0;
  virtual Result<void, FsError> delete_file(std::string_view path) noexcept = 0;
};

// Validates and strips "sd:" prefix for kaiHEN private SD fallback (confined to /sloperinaGZ and /ootgz).
inline bool validate_private_sd_path(std::string_view full_path, char out[0x301]) noexcept {
  if (!full_path.starts_with("sd:"))
    return false;
  // TODO(PORT_TODO PT-02): Use remove_prefix(3) instead of substr(3) to avoid throwing STL helper.
  std::string_view p = full_path.substr(3);
  const bool ok_root =
      (p.starts_with("/sloperinaGZ") && (p.size() == 12 || p[12] == '/')) ||
      (p.starts_with("/ootgz") && (p.size() == 6 || p[6] == '/'));
  if (!ok_root || p.size() >= 0x301)
    return false;
  for (usize i = 0; i < p.size(); ++i) {
    if (p[i] == '\\' || p[i] == ':')
      return false;
    if (p[i] == '/') {
      if (i + 1 < p.size() && p[i + 1] == '/')
        return false;
      if (i + 1 < p.size() && p[i + 1] == '.') {
        const bool dot_end = (i + 2 == p.size() || p[i + 2] == '/');
        const bool dotdot_end =
            (i + 2 < p.size() && p[i + 2] == '.' && (i + 3 == p.size() || p[i + 3] == '/'));
        if (dot_end || dotdot_end)
          return false;
      }
    }
  }
  for (usize i = 0; i < 0x301; ++i)
    out[i] = (i < p.size()) ? p[i] : '\0';
  return true;
}

class SdFs final : public IFileSystem {
 public:
  constexpr SdFs() noexcept = default;

  bool mount() noexcept override;
  bool is_mounted() const noexcept override { return mounted_; }
  Result<void, FsError> create_dir(std::string_view path) noexcept override;
  Result<usize, FsError> read_file(std::string_view path, std::span<u8> out) noexcept override;
  Result<void, FsError> write_file(std::string_view path, std::span<const u8> data) noexcept override;
  Result<void, FsError> delete_file(std::string_view path) noexcept override;

 private:
  bool mounted_ = false;
  u32 kaihen_session_ = 0;
};

SdFs& sd_fs() noexcept;

}  // namespace gz::platform
