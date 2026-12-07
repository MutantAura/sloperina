#include "platform/fs.hpp"

#include "core/string.hpp"
#include "platform/got.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/nn_sdk.hpp"
#include "platform/sd_ipc.hpp"

namespace gz::platform {

namespace {

constexpr const char* kSdMount = "sd";
constexpr int kOpenRead = 1;
constexpr int kOpenWrite = 2;
constexpr int kOpenAppend = 4;
constexpr int kWriteFlush = 1;

constinit SdFs g_sd_fs{};

}  // namespace

// TODO(PORT_TODO PT-17): Replace manual nn::fs::CloseFile / sd_ipc_close calls on error paths
// throughout SdFs with RAII ScopedHandle guards.
SdFs& sd_fs() noexcept { return g_sd_fs; }

bool SdFs::mount() noexcept {
  if (mounted_)
    return true;
  if (nn::fs::MountSdCard(kSdMount) == 0 || nn::fs::MountSdCardForDebug(kSdMount) == 0) {
    mounted_ = true;
    return true;
  }

  // Fallback: kaiHEN homebrew SD session via nn::sm::GetServiceHandle.
  const uptr sdk = got_module_of(reinterpret_cast<uptr>(&nn::fs::OpenFile));
  if (!sdk)
    return false;
  using GetServiceFn = u32 (*)(u32*, const char*, usize);
  auto get_service = reinterpret_cast<GetServiceFn>(
      got_export(sdk, "_ZN2nn2sm16GetServiceHandleEPNS_3svc6HandleEPKcm"));
  if (!get_service)
    return false;

  constexpr u32 kRoInit = 4;
  constexpr u32 kRoOpenHomebrew = 65004;
  constexpr u32 kHenFsRoot = 16;
  constexpr u32 kFsOpenSd = 18;
  u32 ro = 0, hen = 0, root = 0, sd = 0;
  u64 pid = 0;
  u32 rc = get_service(&ro, "ldr:ro", 6);
  if (!rc)
    rc = sd_ipc_call(ro, {.command = kRoInit, .input = &pid, .input_size = sizeof(pid), .pid = true, .copy_handle = 0xFFFF8001u});
  if (!rc)
    rc = sd_ipc_call(ro, {.command = kRoOpenHomebrew, .input = &pid, .input_size = sizeof(pid), .pid = true, .out_handle = &hen, .copy_out = true});
  if (!rc)
    rc = sd_ipc_call(hen, {.command = kHenFsRoot, .out_handle = &root, .copy_out = true});
  if (!rc)
    rc = sd_ipc_call(root, {.command = kFsOpenSd, .out_handle = &sd});
  sd_ipc_close(root);
  sd_ipc_close(hen);
  sd_ipc_close(ro);
  if (rc) {
    log_printf("sdfs: kaiHEN SD mount failed (0x%08x)", rc);
    return false;
  }
  kaihen_session_ = sd;
  mounted_ = true;
  log_raw("sdfs: SD mounted through kaiHEN");
  return true;
}

Result<void, FsError> SdFs::create_dir(std::string_view path) noexcept {
  if (!mounted_ && !mount())
    return Err(FsError::NotMounted);
  if (kaihen_session_) {
    char p[0x301];
    if (!validate_private_sd_path(path, p))
      return Err(FsError::InvalidPath);
    const u32 rc = sd_ipc_call(kaihen_session_, {.command = 2, .path = p});
    return (rc == 0 || (rc & 0x1FFu) == 2u) ? Result<void, FsError>{} : Err(FsError::IoError);
  }
  FixedString<0x301> cpath(path);
  const u32 rc = nn::fs::CreateDirectory(cpath.c_str());
  // ResultPathAlreadyExists is fine for idempotent create_dir.
  if (rc != 0 && (rc & 0x1FFu) != 2u)
    return Err(FsError::IoError);
  return {};
}

Result<usize, FsError> SdFs::read_file(std::string_view path, std::span<u8> out) noexcept {
  if (!mounted_ && !mount())
    return Err(FsError::NotMounted);
  if (kaihen_session_) {
    char p[0x301];
    if (!validate_private_sd_path(path, p))
      return Err(FsError::InvalidPath);
    u32 fh = 0;
    const u32 mode = kOpenRead;
    if (sd_ipc_call(kaihen_session_, {.command = 8, .path = p, .input = &mode, .input_size = sizeof(mode), .out_handle = &fh}) != 0)
      return Err(FsError::NotFound);
    i64 fsize = 0;
    const u32 sz_rc = sd_ipc_call(fh, {.command = 4, .output = &fsize, .output_size = sizeof(fsize)});
    if (sz_rc != 0 || fsize < 0) {
      sd_ipc_close(fh);
      return Err(FsError::IoError);
    }
    if (static_cast<usize>(fsize) > out.size()) {
      sd_ipc_close(fh);
      return Err(FsError::BufferTooSmall);
    }
    struct ReadIn { u32 opt; u32 pad; i64 off; u64 size; };
    const ReadIn in{0, 0, 0, static_cast<u64>(fsize)};
    u64 got = 0;
    const u32 rd_rc = sd_ipc_call(fh, {.command = 0, .input = &in, .input_size = sizeof(in), .output = &got, .output_size = sizeof(got), .buffer = out.data(), .buffer_size = static_cast<usize>(fsize), .receive = true, .nonsecure = true});
    sd_ipc_close(fh);
    if (rd_rc != 0)
      return Err(FsError::IoError);
    return static_cast<usize>(got);
  }

  FixedString<0x301> cpath(path);
  nn::fs::FileHandle fh{};
  if (nn::fs::OpenFile(&fh, cpath.c_str(), kOpenRead) != 0)
    return Err(FsError::NotFound);
  long fsize = 0;
  if (nn::fs::GetFileSize(&fsize, fh) != 0 || fsize < 0) {
    nn::fs::CloseFile(fh);
    return Err(FsError::IoError);
  }
  if (static_cast<usize>(fsize) > out.size()) {
    nn::fs::CloseFile(fh);
    return Err(FsError::BufferTooSmall);
  }
  unsigned long got = 0;
  const u32 rc = nn::fs::ReadFile(&got, fh, 0, out.data(), static_cast<unsigned long>(fsize));
  nn::fs::CloseFile(fh);
  if (rc != 0)
    return Err(FsError::IoError);
  return static_cast<usize>(got);
}

Result<void, FsError> SdFs::write_file(std::string_view path, std::span<const u8> data) noexcept {
  if (!mounted_ && !mount())
    return Err(FsError::NotMounted);
  if (kaihen_session_) {
    char p[0x301];
    if (!validate_private_sd_path(path, p))
      return Err(FsError::InvalidPath);
    (void)sd_ipc_call(kaihen_session_, {.command = 1, .path = p});  // DeleteFile (ignore missing)
    struct CreateIn { u32 opt; u32 pad; i64 size; };
    const CreateIn cin{0, 0, static_cast<i64>(data.size())};
    if (sd_ipc_call(kaihen_session_, {.command = 0, .path = p, .input = &cin, .input_size = sizeof(cin)}) != 0)
      return Err(FsError::IoError);
    u32 fh = 0;
    const u32 mode = kOpenWrite | kOpenAppend;
    if (sd_ipc_call(kaihen_session_, {.command = 8, .path = p, .input = &mode, .input_size = sizeof(mode), .out_handle = &fh}) != 0)
      return Err(FsError::IoError);
    struct WriteIn { u32 opt; u32 pad; i64 off; u64 size; };
    const WriteIn win{kWriteFlush, 0, 0, static_cast<u64>(data.size())};
    const u32 wr_rc = sd_ipc_call(fh, {.command = 1, .input = &win, .input_size = sizeof(win), .buffer = const_cast<u8*>(data.data()), .buffer_size = data.size(), .receive = false, .nonsecure = true});
    sd_ipc_close(fh);
    return wr_rc == 0 ? Result<void, FsError>{} : Err(FsError::IoError);
  }

  FixedString<0x301> cpath(path);
  (void)nn::fs::DeleteFile(cpath.c_str());
  if (nn::fs::CreateFile(cpath.c_str(), static_cast<long>(data.size())) != 0)
    return Err(FsError::IoError);
  nn::fs::FileHandle fh{};
  if (nn::fs::OpenFile(&fh, cpath.c_str(), kOpenWrite | kOpenAppend) != 0)
    return Err(FsError::IoError);
  const nn::fs::WriteOption opt{kWriteFlush};
  const u32 rc = nn::fs::WriteFile(fh, 0, data.data(), static_cast<unsigned long>(data.size()), opt);
  nn::fs::CloseFile(fh);
  return rc == 0 ? Result<void, FsError>{} : Err(FsError::IoError);
}

Result<void, FsError> SdFs::delete_file(std::string_view path) noexcept {
  if (!mounted_ && !mount())
    return Err(FsError::NotMounted);
  if (kaihen_session_) {
    char p[0x301];
    if (!validate_private_sd_path(path, p))
      return Err(FsError::InvalidPath);
    return sd_ipc_call(kaihen_session_, {.command = 1, .path = p}) == 0
               ? Result<void, FsError>{}
               : Err(FsError::NotFound);
  }
  FixedString<0x301> cpath(path);
  return nn::fs::DeleteFile(cpath.c_str()) == 0 ? Result<void, FsError>{} : Err(FsError::NotFound);
}

}  // namespace gz::platform
