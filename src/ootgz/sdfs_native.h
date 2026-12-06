/* The existing SDK imports; only the SD adapter calls these directly. */
#ifndef SDFS_NATIVE_H
#define SDFS_NATIVE_H
#include "sdfs.h"
nn_result_t sdk_fs_mount_sd(const char *name) __asm__("_ZN2nn2fs11MountSdCardEPKc");
nn_result_t sdk_fs_mount_sd_debug(const char *name) __asm__("_ZN2nn2fs19MountSdCardForDebugEPKc");
__attribute__((weak)) nn_result_t sdk_fs_create_cache_storage(int index, int64_t size, int64_t journal)
  __asm__("_ZN2nn2fs18CreateCacheStorageEill");
__attribute__((weak)) nn_result_t sdk_fs_mount_cache_storage(const char *name, int index)
  __asm__("_ZN2nn2fs17MountCacheStorageEPKci");
nn_result_t sdk_fs_create_dir(const char *path) __asm__("_ZN2nn2fs15CreateDirectoryEPKc");
nn_result_t sdk_fs_create_file(const char *path, int64_t size) __asm__("_ZN2nn2fs10CreateFileEPKcl");
nn_result_t sdk_fs_delete_file(const char *path) __asm__("_ZN2nn2fs10DeleteFileEPKc");
nn_result_t sdk_fs_open(fs_file_t *out, const char *path, int mode) __asm__("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");
nn_result_t sdk_fs_size(int64_t *out, fs_file_t f) __asm__("_ZN2nn2fs11GetFileSizeEPlNS0_10FileHandleE");
nn_result_t sdk_fs_read(size_t *read, fs_file_t f, int64_t offset, void *buf, size_t size)
  __asm__("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
nn_result_t sdk_fs_write(fs_file_t f, int64_t offset, const void *buf, size_t size, const fs_write_option_t *opt)
  __asm__("_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE");
void sdk_fs_close(fs_file_t f) __asm__("_ZN2nn2fs9CloseFileENS0_10FileHandleE");

#endif
