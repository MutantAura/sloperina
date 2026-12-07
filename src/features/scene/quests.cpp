#include "features/scene/quests.hpp"

#include <array>

#include "app/runtime.hpp"
#include "app/ui/builder.hpp"
#include "core/hash.hpp"
#include "core/string.hpp"
#include "game/gamedata.hpp"
#include "platform/memory.hpp"
#include "platform/svc.hpp"

namespace gz::features {

namespace {

constexpr u32 kMgrReady = 0x70;
constexpr u32 kMgrResync = 0x72;
constexpr u32 kMgrSaveLoading = 0x73;
constexpr u32 kMgrNoResync = 0x75;

constinit QuestsFeature g_quests{};

uptr challenge_mgr() noexcept {
  const auto& rt = app::runtime_state();
  if (!rt.build || !rt.main_base || !rt.build->challenge_mgr_ptr || !rt.build->challenge_set_step)
    return 0;
  auto mgr = platform::safe_mem().read_ptr(rt.main_base + rt.build->challenge_mgr_ptr);
  return (mgr.has_value() && *mgr >= 0x1000u) ? *mgr : 0;
}

void set_quest_stage_action(void* ctx) noexcept {
  const uptr packed = reinterpret_cast<uptr>(ctx);
  const int qi = static_cast<int>(packed >> 8);
  const int si = static_cast<int>(packed & 0xFFu);
  if (qi < 0 || qi >= data_n_quests || si < 0 || si >= data_quests[qi].n_stages)
    return;
  const auto& q = data_quests[qi];
  (void)g_quests.set_stage(q, murmur3(q.stages[si]));
}

}  // namespace

QuestsFeature& quests_feature() noexcept { return g_quests; }

bool QuestsFeature::set_stage(const quest_t& quest, u32 stage_hash) noexcept {
  const auto& rt = app::runtime_state();
  if (const uptr mgr = challenge_mgr()) {
    using SetStepFn = bool (*)(void*, u32, u32, bool, bool, bool);
    auto fn = reinterpret_cast<SetStepFn>(rt.main_base + rt.build->challenge_set_step);
    if (fn(reinterpret_cast<void*>(mgr), quest.key, stage_hash, false, true, true))
      return true;
  }
  if (auto gd = game::active_gamedata(); gd.has_value())
    return gd->set_enum(quest.hash, stage_hash);
  return false;
}

bool QuestsFeature::sync_on_load() noexcept {
  const auto& rt = app::runtime_state();
  const uptr mgr = challenge_mgr();
  if (!mgr || !platform::safe_mem().is_mapped(mgr, kMgrNoResync + 1,
                                              platform::svc::kPermR | platform::svc::kPermW)) {
    return false;
  }
  auto* m = reinterpret_cast<u8*>(mgr);
  if (m[kMgrReady] != 1)
    return false;
  if (rt.build->challenge_select_saved) {
    std::array<u64, 8> node{};
    using SelectSavedFn = void (*)(void*);
    reinterpret_cast<SelectSavedFn>(rt.main_base + rt.build->challenge_select_saved)(node.data());
  }
  m[kMgrSaveLoading] = 1;
  if (m[kMgrNoResync] & 1u)
    return false;
  m[kMgrResync] = 1;
  return true;
}

void QuestsFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [](app::MenuBuilder& scene) {
    scene.submenu("story / quests", [](app::MenuBuilder& sub) {
      for (int i = 0; i < data_n_quests && i < 48; ++i) {
        const auto& q = data_quests[i];
        sub.submenu(q.label, [&, i](app::MenuBuilder& qm) {
          for (int s = 0; s < q.n_stages; ++s) {
            const uptr packed = (static_cast<uptr>(i) << 8) | static_cast<uptr>(s);
            qm.action(q.stages[s], set_quest_stage_action, reinterpret_cast<void*>(packed));
          }
        });
      }
    });
  });
}

bool QuestsFeature::on_remote(std::string_view cmd, std::string_view args,
                              FixedString<512>& out) noexcept {
  if (!iequals(cmd, "quest"))
    return false;
  const usize sp = args.find(' ');
  if (sp == std::string_view::npos) {
    out.append("err: quest <index> <stage>\n");
    return true;
  }
  auto qi = parse_u64(args.substr(0, sp), 10);
  auto stage = trim_ascii(args.substr(sp + 1));
  if (!qi || *qi >= static_cast<u64>(data_n_quests) || stage.empty()) {
    out.append("err: bad quest index or stage\n");
    return true;
  }
  const bool ok = set_stage(data_quests[*qi], murmur3(stage));
  out.append(ok ? "quest ok\n" : "quest failed\n");
  return true;
}

}  // namespace gz::features
