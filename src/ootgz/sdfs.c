/* SD-only fallback through kaiHEN's published homebrew API. The game's save and
 * content mounts continue to use its SDK. The fallback is confined to this mod's
 * two settings directories, with no arbitrary root or raw-storage operations. */
#include "sdfs_native.h"
#include "sd_ipc.h"
#include "got.h"
#include "sys.h"

_Static_assert(sizeof(fs_dir_entry_t) == 0x310 && offsetof(fs_dir_entry_t, size) == 0x308,
               "unexpected directory entry ABI");

typedef nn_result_t (*open_dir_fn)(fs_dir_t *, const char *, int);
typedef nn_result_t (*read_dir_fn)(int64_t *, fs_dir_entry_t *, fs_dir_t, int64_t);
typedef void (*close_dir_fn)(fs_dir_t);
typedef nn_result_t (*delete_tree_fn)(const char *);
static open_dir_fn sdk_open_dir;
static read_dir_fn sdk_read_dir;
static close_dir_fn sdk_close_dir;
static delete_tree_fn sdk_delete_tree;
static uint32_t sd_session;
static unsigned char locked;
typedef struct { uint32_t handle, generation; unsigned kind; } slot_t;
static slot_t slots[64];

static void lock(void) { while (__atomic_test_and_set(&locked, __ATOMIC_ACQUIRE)) sys_sleep_ns(1000000); }
static void unlock(void) { __atomic_clear(&locked, __ATOMIC_RELEASE); }
static bool starts(const char *a, const char *b)
{ while (*b && *a == *b) { a++; b++; } return !*b; }
static uint32_t session(void) { return __atomic_load_n(&sd_session, __ATOMIC_ACQUIRE); }

uintptr_t sdfs_sdk_module(void) { return got_module_of((uintptr_t)&sdk_fs_open); }
bool sdfs_directory_init(void)
{
  if (sdk_open_dir)
    return sdk_read_dir && sdk_close_dir;
  uintptr_t sdk = sdfs_sdk_module();
  if (!sdk)
    return false;
  sdk_read_dir = (read_dir_fn)got_export(sdk, "_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl");
  sdk_close_dir = (close_dir_fn)got_export(sdk, "_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE");
  sdk_delete_tree = (delete_tree_fn)got_export(sdk, "_ZN2nn2fs26DeleteDirectoryRecursivelyEPKc");
  sdk_open_dir = (open_dir_fn)got_export(sdk, "_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci");
  return sdk_open_dir && sdk_read_dir && sdk_close_dir;
}

bool sdfs_can_delete_tree(void)
{
  return sdk_delete_tree || session();
}

bool sdfs_mount(void)
{
  if (session())
    return true;
  if (ootgz_direct_slot(OOTGZ_SLOT_NVN)) {
    if (sdk_fs_create_cache_storage)
      sdk_fs_create_cache_storage(0, 0, 0);
    if (sdk_fs_mount_cache_storage && sdk_fs_mount_cache_storage(SD_MOUNT, 0) == 0) {
      log_printf("settings: SD mounted through cache storage");
      return true;
    }
    return false;
  }
  if (sdk_fs_mount_sd(SD_MOUNT) == 0 || sdk_fs_mount_sd_debug(SD_MOUNT) == 0)
    return true;
  uintptr_t sdk = sdfs_sdk_module();
  typedef uint32_t (*get_service_fn)(uint32_t *, const char *, size_t);
  get_service_fn get_service = sdk ? (get_service_fn)got_export(sdk, "_ZN2nn2sm16GetServiceHandleEPNS_3svc6HandleEPKcm") : 0;
  if (get_service) {
    /* Open a session using kaiHEN's published homebrew API, then open the SD filesystem. */
    enum { RO_INITIALIZE = 4, RO_OPEN_HOMEBREW = 65004, HEN_FILESYSTEM_ROOT = 16, FS_OPEN_SD = 18 };
    uint32_t ro = 0, hen = 0, root = 0, sd = 0;
    uint64_t pid = 0;
    uint32_t rc = get_service(&ro, "ldr:ro", 6);
    if (!rc)
      rc = sd_ipc_call(ro, &(sd_ipc_request_t){
          .command = RO_INITIALIZE, .input = &pid, .input_size = sizeof(pid), .pid = true, .copy_handle = 0xffff8001u });
    if (!rc)
      rc = sd_ipc_call(ro, &(sd_ipc_request_t){
          .command = RO_OPEN_HOMEBREW, .input = &pid, .input_size = sizeof(pid), .pid = true,
          .out_handle = &hen, .copy_out = true });
    if (!rc)
      rc = sd_ipc_call(hen, &(sd_ipc_request_t){ .command = HEN_FILESYSTEM_ROOT, .out_handle = &root, .copy_out = true });
    if (!rc)
      rc = sd_ipc_call(root, &(sd_ipc_request_t){ .command = FS_OPEN_SD, .out_handle = &sd });
    sd_ipc_close(root);
    sd_ipc_close(hen);
    sd_ipc_close(ro);
    if (!rc) {
      __atomic_store_n(&sd_session, sd, __ATOMIC_RELEASE);
      log_printf("settings: SD mounted through kaiHEN");
      return true;
    }
    log_printf("settings: kaiHEN SD mount failed (0x%08x)", (unsigned)rc);
  }
  if (sdk_fs_create_cache_storage)
    sdk_fs_create_cache_storage(0, 0, 0);
  if (sdk_fs_mount_cache_storage && sdk_fs_mount_cache_storage(SD_MOUNT, 0) == 0) {
    log_printf("settings: SD mounted through cache storage");
    return true;
  }
  return false;
}

/* 0: SDK path, 1: valid private SD path, -1: rejected private SD path. */
static int route(const char *path, char out[0x301])
{
  if (!session() || !path || !starts(path, SD_MOUNT ":")) return 0;
  path += sizeof(SD_MOUNT); /* skip name and colon */
  bool allowed = starts(path, "/sloperinaGZ") && (!path[12] || path[12] == '/');
  allowed |= starts(path, "/ootgz") && (!path[6] || path[6] == '/');
  if (!allowed) return -1;
  size_t n = 0;
  for (; n < 0x301 && path[n]; n++) {
    if (path[n] == '\\' || path[n] == ':') return -1;
    if (path[n] == '/' && (path[n+1] == '/' || (path[n+1] == '.' &&
        (!path[n+2] || path[n+2] == '/' || (path[n+2] == '.' && (!path[n+3] || path[n+3] == '/')))))) return -1;
  }
  if (n >= 0x301) return -1;
  memset(out, 0, 0x301); memcpy(out, path, n);
  return 1;
}

static nn_result_t path_call(uint32_t command, const char path[0x301], const void *input, size_t size, uint32_t *handle)
{
  return sd_ipc_call(session(), &(sd_ipc_request_t){.command=command, .path=path,
      .input=input, .input_size=size, .out_handle=handle});
}
static void *allocate(uint32_t handle, unsigned kind)
{
  for (unsigned i = 0; i < 64; i++) if (!slots[i].handle) {
    slots[i].handle = handle; slots[i].kind = kind;
    if (!++slots[i].generation) ++slots[i].generation;
    return (void *)((uintptr_t)slots[i].generation << 16 | i << 1 | 1);
  }
  sd_ipc_close(handle); return 0;
}
static bool tagged(void *p) { return session() && ((uintptr_t)p & 1); }
static slot_t *lookup(void *p, unsigned kind)
{
  uintptr_t token = (uintptr_t)p;
  unsigned i = (token >> 1) & 63;
  if (!tagged(p) || (token & 0xff80) || token >> 48) return 0;
  slot_t *s = &slots[i];
  return s->handle && s->kind == kind && s->generation == token >> 16 ? s : 0;
}

nn_result_t fs_create_file(const char *path, int64_t size)
{
  char wire[0x301]; int route_id = route(path, wire);
  if (!route_id) return sdk_fs_create_file(path, size);
  if (route_id < 0 || size < 0) return SD_IPC_BAD;
  const struct { uint32_t option, pad; int64_t size; } in = {0, 0, size};
  lock(); uint32_t rc = path_call(0, wire, &in, sizeof(in), 0); unlock(); return rc;
}
static nn_result_t simple_path(const char *path, uint32_t cmd, nn_result_t (*native)(const char *))
{
  char wire[0x301]; int route_id = route(path, wire);
  if (!route_id) return native ? native(path) : SD_IPC_BAD;
  if (route_id < 0) return SD_IPC_BAD;
  lock(); uint32_t rc = path_call(cmd, wire, 0, 0, 0); unlock(); return rc;
}
nn_result_t fs_create_dir(const char *p) { return simple_path(p, 2, sdk_fs_create_dir); }
nn_result_t fs_delete_file(const char *p) { return simple_path(p, 1, sdk_fs_delete_file); }
nn_result_t fs_delete_tree(const char *p) { return simple_path(p, 4, sdk_delete_tree); }
static nn_result_t open_private(void **out, const char *wire, int mode, unsigned kind)
{
  uint32_t handle = 0;
  *out = 0;
  lock();
  uint32_t rc = path_call(kind == 1 ? 8 : 9, wire, &mode, sizeof(mode), &handle);
  if (!rc) { *out = allocate(handle, kind); if (!*out) rc = SD_IPC_BAD; }
  unlock(); return rc;
}
nn_result_t fs_open(fs_file_t *out, const char *p, int mode)
{
  char wire[0x301]; int route_id = route(p, wire);
  if (!route_id) return sdk_fs_open(out, p, mode);
  if (route_id < 0) return SD_IPC_BAD;
  return open_private(&out->handle, wire, mode, 1);
}
nn_result_t fs_open_dir(fs_dir_t *out, const char *p, int mode)
{
  char wire[0x301]; int route_id = route(p, wire);
  if (!route_id) return sdk_open_dir ? sdk_open_dir(out, p, mode) : SD_IPC_BAD;
  if (route_id < 0) return SD_IPC_BAD;
  return open_private(&out->handle, wire, mode, 2);
}
nn_result_t fs_size(int64_t *out, fs_file_t f)
{
  if (!tagged(f.handle)) return sdk_fs_size(out, f);
  lock(); slot_t *s = lookup(f.handle, 1);
  uint32_t rc = s ? sd_ipc_call(s->handle, &(sd_ipc_request_t){.command=4, .output=out, .output_size=8}) : SD_IPC_BAD;
  unlock(); return rc;
}
nn_result_t fs_read(size_t *got, fs_file_t f, int64_t offset, void *buffer, size_t size)
{
  if (!tagged(f.handle)) return sdk_fs_read(got, f, offset, buffer, size);
  *got = 0;
  if (offset < 0 || size > INT64_MAX - (uint64_t)offset) return SD_IPC_BAD;
  if (!size) return 0;
  const struct { uint32_t option, pad; int64_t offset; uint64_t size; } in = {0,0,offset,size};
  lock(); slot_t *s = lookup(f.handle, 1);
  uint32_t rc = s ? sd_ipc_call(s->handle, &(sd_ipc_request_t){.command=0, .input=&in, .input_size=sizeof(in),
      .output=got, .output_size=8, .buffer=buffer, .buffer_size=size, .receive=true, .nonsecure=true}) : SD_IPC_BAD;
  unlock();
  if (*got > size) { *got = 0; return SD_IPC_BAD; }
  return rc;
}
nn_result_t fs_write(fs_file_t f, int64_t offset, const void *buffer, size_t size, const fs_write_option_t *opt)
{
  if (!tagged(f.handle)) return sdk_fs_write(f, offset, buffer, size, opt);
  if (!opt || offset < 0 || size > INT64_MAX - (uint64_t)offset) return SD_IPC_BAD;
  const struct { uint32_t option, pad; int64_t offset; uint64_t size; } in = {(uint32_t)opt->flags,0,offset,size};
  lock(); slot_t *s = lookup(f.handle, 1);
  uint32_t rc = s ? sd_ipc_call(s->handle, &(sd_ipc_request_t){.command=1, .input=&in, .input_size=sizeof(in),
      .buffer=(void *)buffer, .buffer_size=size, .nonsecure=true}) : SD_IPC_BAD;
  unlock(); return rc;
}
nn_result_t fs_read_dir(int64_t *count, fs_dir_entry_t *entries, fs_dir_t dir, int64_t max)
{
  if (!tagged(dir.handle)) return sdk_read_dir ? sdk_read_dir(count, entries, dir, max) : SD_IPC_BAD;
  *count = 0;
  if (max <= 0 || (uint64_t)max > UINT32_MAX / sizeof(*entries)) return SD_IPC_BAD;
  lock(); slot_t *s = lookup(dir.handle, 2);
  uint32_t rc = s ? sd_ipc_call(s->handle, &(sd_ipc_request_t){.command=0, .output=count, .output_size=8,
      .buffer=entries, .buffer_size=(size_t)max * sizeof(*entries), .receive=true}) : SD_IPC_BAD;
  unlock();
  if (*count < 0 || *count > max) { *count = 0; return SD_IPC_BAD; }
  return rc;
}
static void close_private(void *handle, unsigned kind)
{
  lock(); slot_t *s = lookup(handle, kind);
  if (s) { sd_ipc_close(s->handle); s->handle = 0; }
  unlock();
}
void fs_close(fs_file_t f) { if (tagged(f.handle)) close_private(f.handle, 1); else sdk_fs_close(f); }
void fs_close_dir(fs_dir_t d)
{ if (tagged(d.handle)) close_private(d.handle, 2); else if (sdk_close_dir) sdk_close_dir(d); }
