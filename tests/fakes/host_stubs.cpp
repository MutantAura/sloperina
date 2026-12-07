// Minimal host-only stubs for Switch-2-only symbols referenced by app/ & features/
// when linking real .cpp files into host unit tests.
#include "app/runtime.hpp"
#include "game/romfs.hpp"
#include "platform/fs.hpp"
#include "platform/got.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::platform {

namespace {
class NullMemory final : public IMemory {
 public:
  void begin_frame() noexcept override {}
  bool is_mapped(uptr, usize, MemPerms) noexcept override { return false; }
  Result<void, MemError> read_bytes(uptr, std::span<u8>) noexcept override { return Err(MemError::Unmapped); }
  Result<void, MemError> write_bytes(uptr, std::span<const u8>) noexcept override { return Err(MemError::Unmapped); }
};
constinit SafeMem g_dummy_safe_mem{};
constinit NpadInput g_dummy_input{};
constinit SdFs g_dummy_sdfs{};
}  // namespace

void SafeMem::begin_frame() noexcept {}
bool SafeMem::is_mapped(uptr, usize, MemPerms) noexcept { return false; }
Result<void, MemError> SafeMem::read_bytes(uptr, std::span<u8>) noexcept { return Err(MemError::Unmapped); }
Result<void, MemError> SafeMem::write_bytes(uptr, std::span<const u8>) noexcept { return Err(MemError::Unmapped); }
SafeMem& safe_mem() noexcept { return g_dummy_safe_mem; }

void NpadInput::update() noexcept {}
const char* NpadInput::hook_game(uptr) noexcept { return nullptr; }
void NpadInput::filter_game_states(void*, int) const noexcept {}
NpadInput& npad_input() noexcept { return g_dummy_input; }

bool SdFs::mount() noexcept { return false; }
Result<void, FsError> SdFs::create_dir(std::string_view) noexcept { return Err(FsError::NotMounted); }
Result<usize, FsError> SdFs::read_file(std::string_view, std::span<u8>) noexcept { return Err(FsError::NotMounted); }
Result<void, FsError> SdFs::write_file(std::string_view, std::span<const u8>) noexcept { return Err(FsError::NotMounted); }
Result<void, FsError> SdFs::delete_file(std::string_view) noexcept { return Err(FsError::NotMounted); }
SdFs& sd_fs() noexcept { return g_dummy_sdfs; }

uptr* got_slot(uptr, std::string_view) noexcept { return nullptr; }
const char* got_hook(uptr, std::string_view, void*, void*, void**) noexcept { return "host stub"; }
void* got_export(uptr, std::string_view) noexcept { return nullptr; }
uptr got_module_of(uptr) noexcept { return 0; }
void log_raw(std::string_view) noexcept {}
void log_printf(const char*, ...) noexcept {}

}  // namespace gz::platform

namespace gz::app {
namespace {
constinit RuntimeState g_host_runtime{};
}
const RuntimeState& runtime_state() noexcept { return g_host_runtime; }
}  // namespace gz::app

namespace gz::game {
GameBuf romfs_read_zs(std::string_view) noexcept { return {}; }
}  // namespace gz::game
