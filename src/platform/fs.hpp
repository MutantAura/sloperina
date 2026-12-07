#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "core/containers.hpp"
#include "core/types.hpp"

namespace gz::platform {

inline constexpr const char* kSdMount = "ootgz";
inline constexpr std::string_view kSdPrefix = "ootgz:";
inline constexpr std::string_view kSdDir = "ootgz:/sloperinaGZ";
inline constexpr std::string_view kSdOldDir = "ootgz:/ootgz";

enum class FsError : u8 {
  NotMounted,
  InvalidPath,
  NotFound,
  IoError,
  BufferTooSmall,
  Unsupported,
};

enum class OpenMode : u8 {
  Read = 1,
  Write = 2,
  AllowAppend = 4,
};

using OpenModes = BitFlags<OpenMode>;

constexpr OpenModes operator|(OpenMode a, OpenMode b) noexcept {
  return OpenModes(a) | OpenModes(b);
}

enum class OpenDirMode : u32 {
  Directories = 1,
  Files = 2,
  All = 3,
};

enum class DirEntryType : i8 {
  Directory = 0,
  File = 1,
};

// Matches Horizon nn::fs::DirectoryEntry and FS service IPC wire layout.
struct DirEntry {
  char name[769]{};
  u8 pad0[3]{};
  DirEntryType type = DirEntryType::File;
  u8 pad1[3]{};
  i64 size = 0;

  std::string_view name_view() const noexcept {
    usize n = 0;
    while (n < sizeof(name) && name[n] != '\0')
      ++n;
    return {name, n};
  }
};
static_assert(sizeof(DirEntry) == 0x310 && offsetof(DirEntry, size) == 0x308,
              "DirEntry must match nn::fs::DirectoryEntry ABI");

struct FsFileHandle {
  void* raw = nullptr;
  constexpr explicit operator bool() const noexcept { return raw != nullptr; }
};

struct FsDirHandle {
  void* raw = nullptr;
  constexpr explicit operator bool() const noexcept { return raw != nullptr; }
};

class ScopedFile;
class ScopedDir;

// Abstract filesystem interface (implemented by SdFs on Switch 2 and FakeFileSystem on host).
class IFileSystem {
 protected:
  ~IFileSystem() = default;

 public:
  virtual bool mount() noexcept = 0;
  virtual bool is_mounted() const noexcept = 0;

  // One-shot helpers
  virtual Result<void, FsError> create_dir(std::string_view path) noexcept = 0;
  virtual Result<usize, FsError> read_file(std::string_view path, std::span<u8> out) noexcept = 0;
  virtual Result<void, FsError> write_file(std::string_view path, std::span<const u8> data) noexcept = 0;
  virtual Result<void, FsError> delete_file(std::string_view path) noexcept = 0;

  // Streaming / offset file operations
  virtual Result<void, FsError> create_file(std::string_view path, i64 size) noexcept = 0;
  virtual Result<FsFileHandle, FsError> open_file(std::string_view path, OpenModes mode) noexcept = 0;
  virtual Result<i64, FsError> file_size(FsFileHandle h) noexcept = 0;
  virtual Result<usize, FsError> read_at(FsFileHandle h, i64 offset, std::span<u8> out) noexcept = 0;
  virtual Result<void, FsError> write_at(FsFileHandle h, i64 offset, std::span<const u8> data,
                                         bool flush = true) noexcept = 0;
  virtual void close_file(FsFileHandle h) noexcept = 0;

  // Directory enumeration & recursive deletion
  virtual Result<FsDirHandle, FsError> open_dir(std::string_view path,
                                                OpenDirMode mode = OpenDirMode::All) noexcept = 0;
  virtual Result<usize, FsError> read_dir(FsDirHandle h, std::span<DirEntry> out) noexcept = 0;
  virtual void close_dir(FsDirHandle h) noexcept = 0;
  virtual Result<void, FsError> delete_tree(std::string_view path) noexcept = 0;
  virtual bool can_delete_tree() const noexcept = 0;

  Result<ScopedFile, FsError> open_scoped_file(std::string_view path, OpenModes mode) noexcept;
  Result<ScopedDir, FsError> open_scoped_dir(std::string_view path,
                                             OpenDirMode mode = OpenDirMode::All) noexcept;
};

// Move-only RAII wrapper for an open streaming file handle.
class ScopedFile {
 public:
  constexpr ScopedFile() noexcept = default;
  ScopedFile(IFileSystem& fs, FsFileHandle handle) noexcept : fs_(&fs), handle_(handle) {}
  ScopedFile(const ScopedFile&) = delete;
  ScopedFile& operator=(const ScopedFile&) = delete;

  ScopedFile(ScopedFile&& o) noexcept : fs_(o.fs_), handle_(o.handle_) {
    o.fs_ = nullptr;
    o.handle_ = {};
  }
  ScopedFile& operator=(ScopedFile&& o) noexcept {
    if (this != &o) {
      close();
      fs_ = o.fs_;
      handle_ = o.handle_;
      o.fs_ = nullptr;
      o.handle_ = {};
    }
    return *this;
  }
  ~ScopedFile() noexcept { close(); }

  explicit operator bool() const noexcept { return fs_ != nullptr && static_cast<bool>(handle_); }
  FsFileHandle handle() const noexcept { return handle_; }

  Result<i64, FsError> size() noexcept {
    return fs_ ? fs_->file_size(handle_) : Err(FsError::IoError);
  }
  Result<usize, FsError> read_at(i64 offset, std::span<u8> out) noexcept {
    return fs_ ? fs_->read_at(handle_, offset, out) : Err(FsError::IoError);
  }
  Result<void, FsError> write_at(i64 offset, std::span<const u8> data, bool flush = true) noexcept {
    return fs_ ? fs_->write_at(handle_, offset, data, flush) : Err(FsError::IoError);
  }

  void close() noexcept {
    if (fs_ && handle_)
      fs_->close_file(handle_);
    fs_ = nullptr;
    handle_ = {};
  }

 private:
  IFileSystem* fs_ = nullptr;
  FsFileHandle handle_{};
};

// Move-only RAII wrapper for an open directory handle.
class ScopedDir {
 public:
  constexpr ScopedDir() noexcept = default;
  ScopedDir(IFileSystem& fs, FsDirHandle handle) noexcept : fs_(&fs), handle_(handle) {}
  ScopedDir(const ScopedDir&) = delete;
  ScopedDir& operator=(const ScopedDir&) = delete;

  ScopedDir(ScopedDir&& o) noexcept : fs_(o.fs_), handle_(o.handle_) {
    o.fs_ = nullptr;
    o.handle_ = {};
  }
  ScopedDir& operator=(ScopedDir&& o) noexcept {
    if (this != &o) {
      close();
      fs_ = o.fs_;
      handle_ = o.handle_;
      o.fs_ = nullptr;
      o.handle_ = {};
    }
    return *this;
  }
  ~ScopedDir() noexcept { close(); }

  explicit operator bool() const noexcept { return fs_ != nullptr && static_cast<bool>(handle_); }
  FsDirHandle handle() const noexcept { return handle_; }

  Result<usize, FsError> read(std::span<DirEntry> out) noexcept {
    return fs_ ? fs_->read_dir(handle_, out) : Err(FsError::IoError);
  }

  void close() noexcept {
    if (fs_ && handle_)
      fs_->close_dir(handle_);
    fs_ = nullptr;
    handle_ = {};
  }

 private:
  IFileSystem* fs_ = nullptr;
  FsDirHandle handle_{};
};

inline Result<ScopedFile, FsError> IFileSystem::open_scoped_file(std::string_view path,
                                                                 OpenModes mode) noexcept {
  auto h = open_file(path, mode);
  if (!h.has_value())
    return Err(h.error());
  return ScopedFile(*this, *h);
}

inline Result<ScopedDir, FsError> IFileSystem::open_scoped_dir(std::string_view path,
                                                               OpenDirMode mode) noexcept {
  auto h = open_dir(path, mode);
  if (!h.has_value())
    return Err(h.error());
  return ScopedDir(*this, *h);
}

enum class PathRoute : i8 {
  Sdk = 0,
  PrivateSd = 1,
  Rejected = -1,
};

inline bool is_sd_mount_path(std::string_view path) noexcept {
  return path.starts_with("ootgz:") || path.starts_with("sd:");
}

// Validates and strips "ootgz:" / "sd:" prefix for kaiHEN private SD fallback
// (strictly confined to /sloperinaGZ and /ootgz, rejecting traversal and backslashes).
inline bool validate_private_sd_path(std::string_view full_path, char out[0x301]) noexcept {
  std::string_view p = full_path;
  if (p.starts_with("ootgz:"))
    p.remove_prefix(6);
  else if (p.starts_with("sd:"))
    p.remove_prefix(3);
  else
    return false;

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

// Decides whether a path goes to nn::fs SDK (e.g. save:, content:, or native SD mount)
// or to kaiHEN private SD IPC.
inline PathRoute route_sd_path(std::string_view path, bool kaihen_active,
                               char out[0x301]) noexcept {
  if (!kaihen_active || !is_sd_mount_path(path))
    return PathRoute::Sdk;
  return validate_private_sd_path(path, out) ? PathRoute::PrivateSd : PathRoute::Rejected;
}

// Base address of the loaded Nintendo SDK module (resolved from nn::fs::OpenFile).
uptr sdk_module() noexcept;

class SdFs final : public IFileSystem {
 public:
  static constexpr usize kMaxPrivateHandles = 64;

  constexpr SdFs() noexcept = default;

  bool mount() noexcept override;
  bool is_mounted() const noexcept override { return mounted_; }

  Result<void, FsError> create_dir(std::string_view path) noexcept override;
  Result<usize, FsError> read_file(std::string_view path, std::span<u8> out) noexcept override;
  Result<void, FsError> write_file(std::string_view path, std::span<const u8> data) noexcept override;
  Result<void, FsError> delete_file(std::string_view path) noexcept override;

  Result<void, FsError> create_file(std::string_view path, i64 size) noexcept override;
  Result<FsFileHandle, FsError> open_file(std::string_view path, OpenModes mode) noexcept override;
  Result<i64, FsError> file_size(FsFileHandle h) noexcept override;
  Result<usize, FsError> read_at(FsFileHandle h, i64 offset, std::span<u8> out) noexcept override;
  Result<void, FsError> write_at(FsFileHandle h, i64 offset, std::span<const u8> data,
                                 bool flush = true) noexcept override;
  void close_file(FsFileHandle h) noexcept override;

  Result<FsDirHandle, FsError> open_dir(std::string_view path,
                                        OpenDirMode mode = OpenDirMode::All) noexcept override;
  Result<usize, FsError> read_dir(FsDirHandle h, std::span<DirEntry> out) noexcept override;
  void close_dir(FsDirHandle h) noexcept override;
  Result<void, FsError> delete_tree(std::string_view path) noexcept override;
  bool can_delete_tree() const noexcept override;

  // Initializes dynamic nn::fs directory symbols from sdk_module() (called lazily).
  bool init_directory_api() noexcept;

  // Host-test helper: bind a mock kaiHEN session without calling nn::fs::MountSdCard.
  void set_kaihen_session_for_test(u32 session) noexcept {
    kaihen_session_ = session;
    mounted_ = (session != 0);
  }

 private:
  struct HandleSlot {
    u32 handle = 0;
    u32 generation = 0;
    u8 kind = 0;  // 1 = file, 2 = dir
  };

  void lock() noexcept;
  void unlock() noexcept;
  u32 session() const noexcept;
  bool is_tagged(void* p) const noexcept;
  void* alloc_slot(u32 ipc_handle, u8 kind) noexcept;
  HandleSlot* lookup_slot(void* token, u8 kind) noexcept;
  void close_private(void* token, u8 kind) noexcept;

  bool mounted_ = false;
  u32 kaihen_session_ = 0;
  unsigned char lock_flag_ = 0;
  std::array<HandleSlot, kMaxPrivateHandles> slots_{};
};

SdFs& sd_fs() noexcept;

}  // namespace gz::platform
