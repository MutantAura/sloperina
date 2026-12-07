#include "features/link/tpose.hpp"

#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/memory.hpp"
#include "platform/svc.hpp"

namespace gz::features {

namespace {
constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsAs = 0x40;
constexpr u32 kAsNext = 0x18;
constexpr u32 kSlotsCount = 0x18;
constexpr u32 kSlotsEntries = 0x20;
constexpr u32 kSlotStride = 0x48;
constexpr u32 kTablePtr = 0x17198;
constexpr u32 kTableInner = 0x08;
constexpr u32 kInnerCap = 0x08;
constexpr u32 kInnerFlags = 0x10;
constexpr u32 kInnerBones = 0x28;
constexpr u16 kFaceRoot = 0x6B;
constexpr u16 kSpine2Child = 0x0B;
constexpr u16 kSpine2Adult = 0x06;

constinit TPoseFeature g_tpose{};
}  // namespace

TPoseFeature& tpose_feature() noexcept { return g_tpose; }

void TPoseFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!enabled)
    return;
  const uptr actor = game::link_actor();
  if (!actor)
    return;
  auto& mem = platform::safe_mem();
  auto comps = mem.read_ptr(actor + kActorComponents);
  auto as = comps ? mem.read_ptr(*comps + kComponentsAs) : Result<uptr, platform::MemError>(Err(platform::MemError::NullOrLow));
  auto n1 = as ? mem.read_ptr(*as + kAsNext) : Result<uptr, platform::MemError>(Err(platform::MemError::NullOrLow));
  auto slots = n1 ? mem.read_ptr(*n1 + kAsNext) : Result<uptr, platform::MemError>(Err(platform::MemError::NullOrLow));
  if (!slots || *slots < 0x1000u)
    return;

  auto count = mem.read<i32>(*slots + kSlotsCount);
  if (!count || *count <= 0 || *count > 16)
    return;

  bool is_child = true;
  if (auto gd = game::active_gamedata(); gd.has_value())
    is_child = gd->get_bool(game::field::kIsChildhood).value_or(true);
  const u16 spine2 = is_child ? kSpine2Child : kSpine2Adult;

  for (i32 i = 0; i < *count; ++i) {
    auto obj = mem.read_ptr(*slots + kSlotsEntries + static_cast<usize>(i) * kSlotStride);
    if (!obj || *obj < 0x1000u)
      continue;
    auto tbl = mem.read_ptr(*obj + kTablePtr);
    if (!tbl || *tbl < 0x1000u)
      continue;
    auto inner = mem.read_ptr(*tbl + kTableInner);
    if (!inner || *inner < 0x1000u)
      continue;
    auto cap = mem.read<u64>(*inner + kInnerCap);
    auto flags = mem.read_ptr(*inner + kInnerFlags);
    auto bones = mem.read_ptr(*inner + kInnerBones);
    if (!cap || *cap < 2 || *cap > 64 || !flags || !bones || (*bones & 3u) != 0)
      continue;
    auto f0 = mem.read<u8>(*flags);
    auto f1 = mem.read<u8>(*flags + 1);
    auto b1 = mem.read<u16>(*bones + 4 + 2);
    if (f0 && f1 && b1 && *f0 == 0x83 && *f1 == 0x80 && (*b1 == kFaceRoot || *b1 == spine2)) {
      (void)mem.write<u16>(*bones + 4 + 2, spine2);
      return;
    }
  }
}

void TPoseFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("actions", [&](app::MenuBuilder& sub) { sub.toggle("ocarina t-pose", enabled); });
  });
}

bool TPoseFeature::on_remote(std::string_view cmd, std::string_view args,
                             FixedString<512>& out) noexcept {
  if (!iequals(cmd, "tpose"))
    return false;
  if (iequals(args, "on")) enabled = true;
  else if (iequals(args, "off")) enabled = false;
  else enabled = !enabled;
  out.append(enabled ? "tpose=on\n" : "tpose=off\n");
  return true;
}

}  // namespace gz::features
