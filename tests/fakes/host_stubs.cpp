// Minimal host-only stubs for Switch-2-only symbols referenced by app/ & features/
// when linking real .cpp files into host unit tests.
#include "app/runtime.hpp"
#include "game/events.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/input.hpp"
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
}  // namespace gz::game
