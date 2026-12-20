// The SD adapter on the host: a filesystem that is never mounted. A suite that links the real adapter
// (src/platform/fs.cpp) ahead of the host library leaves this unit out.
#include "platform/fs.hpp"

namespace gz::platform {

namespace {
constinit SdFs g_dummy_sdfs{};
}  // namespace

uptr sdk_module() noexcept { return 0; }
bool SdFs::mount() noexcept { return false; }
bool SdFs::init_directory_api() noexcept { return false; }
bool SdFs::can_delete_tree() const noexcept { return false; }
Result<void, FsError> SdFs::create_dir(std::string_view) noexcept {
  return Err(FsError::NotMounted);
}
Result<void, FsError> SdFs::create_file(std::string_view, i64) noexcept {
  return Err(FsError::NotMounted);
}
Result<void, FsError> SdFs::delete_file(std::string_view) noexcept {
  return Err(FsError::NotMounted);
}
Result<FsFileHandle, FsError> SdFs::open_file(std::string_view, OpenModes) noexcept {
  return Err(FsError::NotMounted);
}
Result<i64, FsError> SdFs::file_size(FsFileHandle) noexcept { return Err(FsError::NotMounted); }
Result<usize, FsError> SdFs::read_at(FsFileHandle, i64, std::span<u8>) noexcept {
  return Err(FsError::NotMounted);
}
Result<void, FsError> SdFs::write_at(FsFileHandle, i64, std::span<const u8>, bool) noexcept {
  return Err(FsError::NotMounted);
}
void SdFs::close_file(FsFileHandle) noexcept {}
Result<FsDirHandle, FsError> SdFs::open_dir(std::string_view, OpenDirMode) noexcept {
  return Err(FsError::NotMounted);
}
Result<usize, FsError> SdFs::read_dir(FsDirHandle, std::span<DirEntry>) noexcept {
  return Err(FsError::NotMounted);
}
void SdFs::close_dir(FsDirHandle) noexcept {}
Result<void, FsError> SdFs::delete_tree(std::string_view) noexcept {
  return Err(FsError::NotMounted);
}
SdFs& sd_fs() noexcept { return g_dummy_sdfs; }

}  // namespace gz::platform
