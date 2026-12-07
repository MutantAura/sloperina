// Minimal host-only stubs for Switch-2-only symbols referenced by app/ & features/
// when linking real .cpp files into host unit tests.
// TODO(PORT_TODO PT-09): Once src/game/*.cpp take game::GameEnv (IMemory&) instead of
// calling app::runtime_state(), delete these game:: stubs and link real game/*.cpp with FakeMemory.
#include "app/runtime.hpp"
#include "game/actors.hpp"
#include "game/events.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "game/pouch.hpp"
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
  bool is_mapped(uptr, usize, u32) noexcept override { return false; }
  Result<void, MemError> read_bytes(uptr, std::span<u8>) noexcept override { return Err(MemError::Unmapped); }
  Result<void, MemError> write_bytes(uptr, std::span<const u8>) noexcept override { return Err(MemError::Unmapped); }
};
constinit SafeMem g_dummy_safe_mem{};
constinit NpadInput g_dummy_input{};
constinit SdFs g_dummy_sdfs{};
}  // namespace

void SafeMem::begin_frame() noexcept {}
bool SafeMem::is_mapped(uptr, usize, u32) noexcept { return false; }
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
uptr link_actor() noexcept { return 0; }
std::optional<HealthPair> link_health() noexcept { return std::nullopt; }
std::optional<Vec3> link_drawn_pos() noexcept { return std::nullopt; }
i32* link_magic_meter() noexcept { return nullptr; }
u32 frame_counter() noexcept { return 0; }
bool event_running() noexcept { return false; }
bool request_banc_change(std::string_view, std::string_view, std::string_view) noexcept { return false; }
std::optional<CctHandles> link_cct() noexcept { return std::nullopt; }
bool cct_set_position(const CctHandles&, Vec3) noexcept { return false; }
bool cct_set_velocity(const CctHandles&, Vec3) noexcept { return false; }
bool cct_force_no_hit(const CctHandles&, bool) noexcept { return false; }
usize collect_actors(FixedVec<ActorInfo, 128>& out) noexcept { out.clear(); return 0; }
bool pouch_add_now(std::string_view, bool) noexcept { return false; }
bool pouch_remove_now(std::string_view) noexcept { return false; }
i32 pouch_stock(std::string_view) noexcept { return -1; }
void pouch_refresh_ui() noexcept {}
u8* romfs_read_zs(std::string_view, usize*) noexcept { return nullptr; }
}  // namespace gz::game
