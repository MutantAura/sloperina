#include "platform/fs.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

#include "core/alloc.hpp"
#include "core/string.hpp"
#include "platform/got.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/nn_sdk.hpp"
#include "platform/sd_ipc.hpp"
#include "platform/svc.hpp"

namespace gz::platform {

namespace {

constexpr int kWriteFlush = 1;
constexpr u8 kKindFile = 1;
constexpr u8 kKindDir = 2;

using OpenDirFn = u32 (*)(nn::fs::DirectoryHandle*, const char*, int);
using ReadDirFn = u32 (*)(i64*, DirEntry*, nn::fs::DirectoryHandle, i64);
using CloseDirFn = void (*)(nn::fs::DirectoryHandle);
using DeleteTreeFn = u32 (*)(const char*);

constinit OpenDirFn g_sdk_open_dir = nullptr;
constinit ReadDirFn g_sdk_read_dir = nullptr;
constinit CloseDirFn g_sdk_close_dir = nullptr;
constinit DeleteTreeFn g_sdk_delete_tree = nullptr;

constinit SdFs g_sd_fs{};

struct IoIn {
  u32 option;
  u32 pad;
  i64 offset;
  u64 size;
};

// Rewrites legacy "sd:" prefix to our private mount name "ootgz:" for nn::fs SDK calls.
// Game mounts ("save:", "content:", etc.) and "ootgz:" pass through untouched.
FixedString<0x301> sdk_path(std::string_view path) noexcept {
  FixedString<0x301> out;
  if (path.starts_with("sd:")) {
    out.cat(kSdPrefix, sv_slice(path, 3));
  } else {
    out.cat(path);
  }
  // nn::fs::OpenDirectory aborts with 2002-6005 (InvalidPath) on bare mount roots like "save:".
  if (!out.empty() && out.view().back() == ':')
    out.push_back('/');
  return out;
}

[[nodiscard]] Result<void, FsError> ok_or(bool ok, FsError err) noexcept {
  return ok ? Result<void, FsError>{} : Err(err);
}

// True when handle `h` is non-null, `offset >= 0`, and [offset, offset + size) fits in an i64 range.
bool valid_io_range(FsFileHandle h, i64 offset, usize size) noexcept {
  return h && offset >= 0 &&
         static_cast<u64>(size) <=
             static_cast<u64>(std::numeric_limits<i64>::max()) - static_cast<u64>(offset);
}

u32 path_call(u32 session, u32 command, const SdWirePath& path, const void* input, usize size,
              u32* out_handle) noexcept {
  return sd_ipc_call(session, {.command = command,
                               .path = path.data(),
                               .input = input,
                               .input_size = size,
                               .out_handle = out_handle});
}

}  // namespace

uptr sdk_module() noexcept {
  return got_module_of(reinterpret_cast<uptr>(&nn::fs::OpenFile));
}

SdFs& sd_fs() noexcept { return g_sd_fs; }

void SdFs::lock() noexcept {
  while (lock_flag_.test_and_set(std::memory_order_acquire))
    svc::sleep_ns(1000000);
}

void SdFs::unlock() noexcept { lock_flag_.clear(std::memory_order_release); }

u32 SdFs::session() const noexcept { return kaihen_session_.load(std::memory_order_acquire); }

Result<PathRoute, FsError> SdFs::route(std::string_view path, SdWirePath& wire) noexcept {
  if (is_sd_mount_path(path) && !mounted_ && !mount())
    return Err(FsError::NotMounted);
  const PathRoute r = route_sd_path(path, session() != 0, wire);
  if (r == PathRoute::Rejected)
    return Err(FsError::InvalidPath);
  return r;
}

template <typename SdkFn>
Result<u32, FsError> SdFs::path_rc(std::string_view path, u32 command, SdkFn&& sdk_fn,
                                   const void* input, usize input_size) noexcept {
  SdWirePath wire;
  GZ_TRY(r, route(path, wire));
  if (r == PathRoute::PrivateSd)
    return note(private_path_call(command, wire, input, input_size));
  const auto cpath = sdk_path(path);
  return note(sdk_fn(cpath.c_str()));
}

u32 SdFs::private_path_call(u32 command, const SdWirePath& wire, const void* input,
                            usize input_size, u32* out_handle) noexcept {
  const auto guard = locked();
  return path_call(session(), command, wire, input, input_size, out_handle);
}

void* SdFs::private_open(u32 command, const SdWirePath& wire, int mode, u8 kind) noexcept {
  const auto guard = locked();
  u32 ipc_handle = 0;
  const u32 rc = path_call(session(), command, wire, &mode, sizeof(mode), &ipc_handle);
  note(rc);
  if (rc != 0)
    return nullptr;
  return alloc_slot(ipc_handle, kind);
}

u32 SdFs::private_handle_call(void* token, u8 kind, SdIpcRequest req) noexcept {
  const auto guard = locked();
  HandleSlot* s = lookup_slot(token, kind);
  return s ? sd_ipc_call(s->handle, req) : kSdIpcBad;
}

bool SdFs::is_tagged(void* p) const noexcept {
  return session() != 0 && (reinterpret_cast<uptr>(p) & 1u) != 0;
}

void* SdFs::alloc_slot(u32 ipc_handle, u8 kind) noexcept {
  const auto free_slot = std::ranges::find(slots_, 0u, &HandleSlot::handle);
  if (free_slot == slots_.end()) {
    sd_ipc_close(ipc_handle);
    return nullptr;
  }
  free_slot->handle = ipc_handle;
  free_slot->kind = kind;
  if (!++free_slot->generation)
    ++free_slot->generation;
  const auto index = static_cast<uptr>(free_slot - slots_.begin());
  const uptr token = (static_cast<uptr>(free_slot->generation) << 16) | (index << 1) | 1u;
  return reinterpret_cast<void*>(token);
}

SdFs::HandleSlot* SdFs::lookup_slot(void* p, u8 kind) noexcept {
  const uptr token = reinterpret_cast<uptr>(p);
  const usize i = (token >> 1) & 63u;
  if (!is_tagged(p) || (token & 0xFF80u) != 0 || (token >> 48) != 0)
    return nullptr;
  HandleSlot* s = &slots_[i];
  return (s->handle && s->kind == kind && s->generation == static_cast<u32>(token >> 16)) ? s
                                                                                          : nullptr;
}

void SdFs::close_private(void* token, u8 kind) noexcept {
  const auto guard = locked();
  if (HandleSlot* s = lookup_slot(token, kind)) {
    sd_ipc_close(s->handle);
    s->handle = 0;
  }
}

bool SdFs::init_directory_api() noexcept {
  if (g_sdk_open_dir)
    return g_sdk_read_dir != nullptr && g_sdk_close_dir != nullptr;
  const uptr sdk = sdk_module();
  if (!sdk)
    return false;
  resolve_export(sdk, "_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl",
                 g_sdk_read_dir);
  resolve_export(sdk, "_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE", g_sdk_close_dir);
  resolve_export(sdk, "_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc", g_sdk_delete_tree);
  resolve_export(sdk, "_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci", g_sdk_open_dir);
  return g_sdk_open_dir != nullptr && g_sdk_read_dir != nullptr && g_sdk_close_dir != nullptr;
}

bool SdFs::can_delete_tree() const noexcept {
  return g_sdk_delete_tree != nullptr || session() != 0;
}

bool SdFs::mount() noexcept {
  if (mounted_ || session() != 0) {
    mounted_ = true;
    return true;
  }
  if (mount_tried_)
    return false;
  mount_tried_ = true;
  if (nn::fs::MountSdCard(kSdMount) == 0 || nn::fs::MountSdCardForDebug(kSdMount) == 0) {
    mounted_ = true;
    return true;
  }

  // Fallback: kaiHEN homebrew SD session via nn::sm::GetServiceHandle.
  const uptr sdk = sdk_module();
  if (!sdk)
    return false;
  using GetServiceFn = u32 (*)(u32*, const char*, usize);
  GetServiceFn get_service = nullptr;
  if (!resolve_export(sdk, "_ZN2nn2sm16GetServiceHandleEPNS_3svc6HandleEPKcm", get_service))
    return false;

  constexpr u32 kRoInit = 4;
  constexpr u32 kRoOpenHomebrew = 65004;
  constexpr u32 kHenFsRoot = 16;
  constexpr u32 kFsOpenSd = 18;
  u32 ro = 0, hen = 0, root = 0, sd = 0;
  const ScopeExit close_handles([&]() noexcept {
    sd_ipc_close(sd);
    sd_ipc_close(root);
    sd_ipc_close(hen);
    sd_ipc_close(ro);
  });
  u64 pid = 0;
  u32 rc = get_service(&ro, "ldr:ro", 6);
  if (!rc) {
    rc = sd_ipc_call(ro, {.command = kRoInit,
                          .input = &pid,
                          .input_size = sizeof(pid),
                          .pid = true,
                          .copy_handle = 0xFFFF8001u});
  }
  if (!rc) {
    rc = sd_ipc_call(ro, {.command = kRoOpenHomebrew,
                          .input = &pid,
                          .input_size = sizeof(pid),
                          .pid = true,
                          .out_handle = &hen,
                          .copy_out = true});
  }
  if (!rc)
    rc = sd_ipc_call(hen, {.command = kHenFsRoot, .out_handle = &root, .copy_out = true});
  if (!rc)
    rc = sd_ipc_call(root, {.command = kFsOpenSd, .out_handle = &sd});
  if (rc) {
    log_printf("settings: kaiHEN SD mount failed (0x%08x)", rc);
    return false;
  }
  kaihen_session_.store(std::exchange(sd, 0u), std::memory_order_release);
  mounted_ = true;
  log_printf("settings: SD mounted through kaiHEN");
  return true;
}

Result<void, FsError> SdFs::create_dir(std::string_view path) noexcept {
  GZ_TRY(rc, path_rc(path, 2, nn::fs::CreateDirectory));
  return ok_or(rc == 0 || (rc & 0x1FFu) == 2u, FsError::IoError);
}

Result<void, FsError> SdFs::create_file(std::string_view path, i64 size) noexcept {
  if (size < 0)
    return Err(FsError::InvalidPath);
  struct CreateIn {
    u32 option;
    u32 pad;
    i64 size;
  };
  const CreateIn in{0, 0, size};
  GZ_TRY(rc, path_rc(
                 path, 0,
                 [size](const char* p) noexcept {
                   return nn::fs::CreateFile(p, static_cast<long>(size));
                 },
                 &in, sizeof(in)));
  return ok_or(rc == 0, FsError::IoError);
}

Result<void, FsError> SdFs::delete_file(std::string_view path) noexcept {
  GZ_TRY(rc, path_rc(path, 1, nn::fs::DeleteFile));
  return ok_or(rc == 0, FsError::NotFound);
}

Result<void, FsError> SdFs::delete_tree(std::string_view path) noexcept {
  SdWirePath wire;
  GZ_TRY(r, route(path, wire));
  if (r == PathRoute::PrivateSd)
    return ok_or(note(private_path_call(4, wire)) == 0, FsError::IoError);
  init_directory_api();
  if (!g_sdk_delete_tree)
    return Err(FsError::Unsupported);
  const auto cpath = sdk_path(path);
  return ok_or(note(g_sdk_delete_tree(cpath.c_str())) == 0, FsError::IoError);
}

Result<FsFileHandle, FsError> SdFs::open_file(std::string_view path, OpenModes mode) noexcept {
  const int raw_mode = static_cast<int>(mode.raw());
  SdWirePath wire;
  GZ_TRY(r, route(path, wire));
  if (r == PathRoute::PrivateSd) {
    void* token = private_open(8, wire, raw_mode, kKindFile);
    if (!token)
      return Err(FsError::NotFound);
    return FsFileHandle{token};
  }

  const auto cpath = sdk_path(path);
  nn::fs::FileHandle fh{};
  if (note(nn::fs::OpenFile(&fh, cpath.c_str(), raw_mode)) != 0)
    return Err(FsError::NotFound);
  return FsFileHandle{fh.handle};
}

Result<i64, FsError> SdFs::file_size(FsFileHandle h) noexcept {
  if (!h)
    return Err(FsError::IoError);
  i64 out_size = 0;
  u32 rc = 0;
  if (is_tagged(h.raw)) {
    rc = note_call(h.raw, kKindFile,
                   {.command = 4, .output = &out_size, .output_size = sizeof(out_size)});
  } else {
    long sdk_size = 0;
    rc = note(nn::fs::GetFileSize(&sdk_size, nn::fs::FileHandle{h.raw}));
    out_size = static_cast<i64>(sdk_size);
  }
  if (rc != 0 || out_size < 0)
    return Err(FsError::IoError);
  return out_size;
}

Result<usize, FsError> SdFs::read_at(FsFileHandle h, i64 offset, std::span<u8> out) noexcept {
  if (!valid_io_range(h, offset, out.size()))
    return Err(FsError::IoError);
  if (out.empty())
    return static_cast<usize>(0);

  u64 got = 0;
  u32 rc = 0;
  if (is_tagged(h.raw)) {
    const IoIn in{0, 0, offset, static_cast<u64>(out.size())};
    rc = note_call(h.raw, kKindFile,
                   {.command = 0,
                    .input = &in,
                    .input_size = sizeof(in),
                    .output = &got,
                    .output_size = sizeof(got),
                    .buffer = out.data(),
                    .buffer_size = out.size(),
                    .receive = true,
                    .nonsecure = true});
  } else {
    unsigned long sdk_got = 0;
    rc = note(nn::fs::ReadFile(&sdk_got, nn::fs::FileHandle{h.raw}, static_cast<long>(offset),
                               out.data(), static_cast<unsigned long>(out.size())));
    got = static_cast<u64>(sdk_got);
  }
  if (rc != 0 || got > out.size())
    return Err(FsError::IoError);
  return static_cast<usize>(got);
}

Result<void, FsError> SdFs::write_at(FsFileHandle h, i64 offset, std::span<const u8> data,
                                     bool flush) noexcept {
  if (!valid_io_range(h, offset, data.size()))
    return Err(FsError::IoError);
  if (data.empty())
    return {};

  const u32 opt_flags = flush ? static_cast<u32>(kWriteFlush) : 0u;
  u32 rc = 0;
  if (is_tagged(h.raw)) {
    const IoIn in{opt_flags, 0, offset, static_cast<u64>(data.size())};
    rc = note_call(h.raw, kKindFile,
                   {.command = 1,
                    .input = &in,
                    .input_size = sizeof(in),
                    .buffer = const_cast<u8*>(data.data()),
                    .buffer_size = data.size(),
                    .receive = false,
                    .nonsecure = true});
  } else {
    const nn::fs::WriteOption opt{static_cast<int>(opt_flags)};
    rc = note(nn::fs::WriteFile(nn::fs::FileHandle{h.raw}, static_cast<long>(offset), data.data(),
                                static_cast<unsigned long>(data.size()), opt));
  }
  return ok_or(rc == 0, FsError::IoError);
}

void SdFs::close_file(FsFileHandle h) noexcept {
  if (!h)
    return;
  if (is_tagged(h.raw))
    close_private(h.raw, kKindFile);
  else
    nn::fs::CloseFile(nn::fs::FileHandle{h.raw});
}

Result<FsDirHandle, FsError> SdFs::open_dir(std::string_view path, OpenDirMode mode) noexcept {
  const int raw_mode = static_cast<int>(mode);
  SdWirePath wire;
  GZ_TRY(r, route(path, wire));
  if (r == PathRoute::PrivateSd) {
    void* token = private_open(9, wire, raw_mode, kKindDir);
    if (!token)
      return Err(FsError::NotFound);
    return FsDirHandle{token};
  }

  if (!init_directory_api())
    return Err(FsError::Unsupported);
  const auto cpath = sdk_path(path);
  nn::fs::DirectoryHandle dh{};
  if (note(g_sdk_open_dir(&dh, cpath.c_str(), raw_mode)) != 0)
    return Err(FsError::NotFound);
  return FsDirHandle{dh.handle};
}

Result<usize, FsError> SdFs::read_dir(FsDirHandle h, std::span<DirEntry> out) noexcept {
  if (!h || out.empty())
    return static_cast<usize>(0);
  if (out.size() > static_cast<usize>(UINT32_MAX) / sizeof(DirEntry))
    return Err(FsError::IoError);

  i64 count = 0;
  u32 rc = 0;
  if (is_tagged(h.raw)) {
    rc = note_call(h.raw, kKindDir,
                   {.command = 0,
                    .output = &count,
                    .output_size = sizeof(count),
                    .buffer = out.data(),
                    .buffer_size = out.size() * sizeof(DirEntry),
                    .receive = true,
                    .nonsecure = false});
  } else {
    if (!g_sdk_read_dir)
      return Err(FsError::Unsupported);
    rc = note(g_sdk_read_dir(&count, out.data(), nn::fs::DirectoryHandle{h.raw},
                             static_cast<i64>(out.size())));
  }
  if (rc != 0 || count < 0 || static_cast<usize>(count) > out.size())
    return Err(FsError::IoError);
  return static_cast<usize>(count);
}

void SdFs::close_dir(FsDirHandle h) noexcept {
  if (!h)
    return;
  if (is_tagged(h.raw))
    close_private(h.raw, kKindDir);
  else if (g_sdk_close_dir)
    g_sdk_close_dir(nn::fs::DirectoryHandle{h.raw});
}

}  // namespace gz::platform
