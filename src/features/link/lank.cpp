#include "features/link/lank.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "app/lang.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/containers.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/link/levitate.hpp"
#include "features/link/position.hpp"
#include "features/scene/warp.hpp"
#include "game/game_patch.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

constexpr usize kPrefixLen = 13;  // "Player_Child_" / "Player_Adult_"
constexpr std::string_view kChildPrefix = "Player_Child_";
constexpr std::string_view kAdultPrefix = "Player_Adult_";
constexpr std::string_view kKey = "ModelProjectName";
constexpr std::array<std::string_view, 6> kSharedSets = {{
    "Demo_Animation",
    "01_Animation",
    "02_Animation",
    "03_Animation",
    "04_Animation",
    "Cba_Animation",
}};
constexpr std::array<std::string_view, 2> kAdultOnly = {{
    "Player_Adult_02_H_Animation",
    "Player_Dark_Animation",
}};
constexpr u32 kAnchor = 0x79616C50u;  // "Play" LE

constexpr std::array<std::string_view, 3> kModeNames = {{"nothing", "lank", "lonk"}};

constexpr u32 kStartMaxFrames = 1800;
constexpr u32 kSettleFrames = 30;
constexpr u32 kPutBackMaxFrames = 120;
constexpr u32 kPutBackRetry = 20;
constexpr f32 kPutBackNearSq = 0.3f * 0.3f;

bool string_at(std::span<const u8> data, usize at, std::string_view s) noexcept {
  const usize n = s.size() + 1;
  return at <= data.size() && n <= data.size() - at &&
         std::memcmp(data.data() + at, s.data(), s.size()) == 0 && data[at + s.size()] == 0;
}

bool same_prefix(const u8* p, std::string_view prefix) noexcept {
  return std::memcmp(p, prefix.data(), kPrefixLen) == 0;
}

bool shared_name_at(std::span<const u8> data, usize at) noexcept {
  if (at > data.size() || data.size() - at < kPrefixLen)
    return false;
  if (!same_prefix(data.data() + at, kChildPrefix) &&
      !same_prefix(data.data() + at, kAdultPrefix)) {
    return false;
  }
  return std::ranges::any_of(kSharedSets,
                             [&](std::string_view suffix) { return string_at(data, at + kPrefixLen, suffix); });
}

i32 fix_lank_patch(const game::GamePatch& patch, std::span<u8> data, bool on) noexcept {
  return lank_swap_names(data, static_cast<int>(patch.user), on);
}

consteval game::GamePatch make_lank_patch(const char* pack, const char* file, int age) noexcept {
  return {pack, file, fix_lank_patch, kAnchor, 128, 320, 1u << 20, age, false, false, {}};
}

constinit std::array<game::GamePatch, 2> g_patches = {{
    make_lank_patch("content:/Pack/Actor/Player_Child.pack.zs",
                    "Component/AnimationParam/Player_Child.engine__component__AnimationParam.bgyml",
                    kLankChild),
    make_lank_patch("content:/Pack/Actor/Player_Adult.pack.zs",
                    "Component/AnimationParam/Player.engine__component__AnimationParam.bgyml",
                    kLankAdult),
}};

// The age the map Link is in was made for, by its name; the age he is when it has none.
int current_map_age() noexcept {
  const auto map = game::current_map();
  const std::string_view name = map.view();
  if (name.contains("_Child"))
    return kAgeChild;
  if (name.contains("_Adult"))
    return kAgeAdult;
  return age_feature().current();
}

void on_apply_action() noexcept {
  if (g_lank.apply())
    app::menu_system().set_open(false);  // so the reload can be watched
}

}  // namespace

i32 lank_swap_names(std::span<u8> data, int age, bool on) noexcept {
  usize key = 0;
  while (key < data.size() && !string_at(data, key, kKey))
    ++key;
  if (key >= data.size())
    return -1;

  FixedVec<usize, 2 * kSharedSets.size()> names{};
  bool adult_list = false;
  for (usize at = key + kKey.size() + 1; at < data.size(); ++at) {
    if (data[at - 1] != 0)
      continue;
    if (shared_name_at(data, at) && !names.push_back(at))
      return -1;
    adult_list = adult_list ||
                 std::ranges::any_of(kAdultOnly, [&](std::string_view a) { return string_at(data, at, a); });
  }
  if (names.size() != kSharedSets.size() || (adult_list ? kLankAdult : kLankChild) != age)
    return -1;

  const std::string_view want = ((age == kLankChild) == on) ? kAdultPrefix : kChildPrefix;
  i32 changed = 0;
  for (const usize at : names) {
    if (!same_prefix(data.data() + at, want)) {
      std::memcpy(data.data() + at, want.data(), kPrefixLen);
      ++changed;
    }
  }
  return changed;
}

constinit LankFeature g_lank{};

const char* LankFeature::on_module_init(uptr /*main_base*/) noexcept {
  (void)game::game_patch_add(&g_patches[0]);
  (void)game::game_patch_add(&g_patches[1]);
  return nullptr;
}

void LankFeature::mode_choose(int mode) noexcept {
  if (mode >= kLankModeOff && mode <= kLankModeLonk) {
    lank_enabled = (mode == kLankModeLank);
    lonk_enabled = (mode == kLankModeLonk);
  }
}

bool LankFeature::remake_start(int target_age) noexcept {
  if (remake_pending()) {
    render::post_notice("link is being made again: wait for it");
    return false;
  }
  const int cur = age_feature().current();
  if (!game::link_actor() || cur < 0) {
    render::post_notice("can't make link again: no link here");
    return false;
  }
  remake_target_age_ = (target_age == kAgeChild) ? kAgeChild : kAgeAdult;
  remake_restore_clothes_ = (cur == remake_target_age_);
  remake_saved_tunic_.clear();
  remake_saved_boots_.clear();
  if (auto t = game::gd_get<FixedString<64>>(game::field::kEquipTunic); t.has_value())
    remake_saved_tunic_.assign(t->view());
  if (auto b = game::gd_get<FixedString<64>>(game::field::kEquipBoots); b.has_value())
    remake_saved_boots_.assign(b->view());
  if (auto p = game::link_drawn_pos(); p.has_value()) {
    remake_spot_ = *p;
    remake_have_spot_ = true;
  } else {
    remake_have_spot_ = false;
  }
  remake_phase_ = RemakePhase::Starting;
  remake_start_frame_ = game::frame_counter();
  return true;
}

void LankFeature::remake_start_load(int age, bool to_target) noexcept {
  if (!age_feature().reload_map_as(age)) {
    remake_phase_ = RemakePhase::Idle;  // reload_map_as said why
    return;
  }
  remake_start_frame_ = game::frame_counter();
  remake_lost_ = false;
  remake_found_frame_ = 0;
  remake_phase_ = to_target ? RemakePhase::ToTarget : RemakePhase::ThroughOther;
}

void LankFeature::remake_finish() noexcept {
  remake_phase_ = RemakePhase::Idle;
  render::post_notice("link made again");
}

void LankFeature::on_frame(bool /*menu_open*/) noexcept {
  if (!remake_pending())
    return;
  const u32 now = game::frame_counter();

  const auto handle_load_phase = [&](bool is_through_other) {
    if (warp_feature().abandoned()) {
      remake_phase_ = RemakePhase::Idle;
      render::post_notice("link wasn't made again: the map didn't reload");  // age's frame puts the age back
      return;
    }
    if (warp_feature().pending())
      return;
    if (levitate_feature().record_status() != LinkRecordStatus::Ready) {
      remake_lost_ = true;
      remake_found_frame_ = 0;
      return;
    }
    if (!remake_lost_)
      return;
    if (warp_feature().event_running()) {
      remake_found_frame_ = 0;
      return;
    }
    if (!remake_found_frame_)
      remake_found_frame_ = now;
    if (now - remake_found_frame_ < kSettleFrames)
      return;

    if (is_through_other) {
      remake_start_load(remake_target_age_, true);
      return;
    }
    if (remake_restore_clothes_) {
      (void)game::gd_set_str(game::field::kEquipTunic, remake_saved_tunic_.view());
      (void)game::gd_set_str(game::field::kEquipBoots, remake_saved_boots_.view());
    }
    if (!remake_have_spot_) {
      remake_finish();
      return;
    }
    remake_phase_ = RemakePhase::PutBack;
    remake_start_frame_ = now;
  };

  switch (remake_phase_) {
    case RemakePhase::Idle:
      break;
    case RemakePhase::Starting: {
      const int cur = age_feature().current();
      if (game::game_patch_searching() || warp_feature().pending() ||
          warp_feature().event_running() ||
          levitate_feature().record_status() != LinkRecordStatus::Ready || cur < 0) {
        if (now - remake_start_frame_ > kStartMaxFrames) {
          remake_phase_ = RemakePhase::Idle;
          render::post_notice("link wasn't made again: the game stayed busy");
        }
        return;
      }
      if (cur != remake_target_age_) {
        platform::log_printf("remake: one load, to %s",
                             remake_target_age_ == kAgeChild ? "child" : "adult");
        remake_start_load(remake_target_age_, true);
      } else {
        const int other = (remake_target_age_ == kAgeChild) ? kAgeAdult : kAgeChild;
        platform::log_printf("remake: two loads, through %s", other == kAgeChild ? "child" : "adult");
        remake_start_load(other, false);
      }
      break;
    }
    case RemakePhase::ThroughOther:
      handle_load_phase(true);
      break;
    case RemakePhase::ToTarget:
      handle_load_phase(false);
      break;
    case RemakePhase::PutBack:
      if (auto at = game::link_drawn_pos(); at.has_value()) {
        if (dist_sq_xz(*at, remake_spot_) <= kPutBackNearSq && !position_feature().busy()) {
          remake_finish();
          return;
        }
      }
      if (now - remake_start_frame_ >= kPutBackMaxFrames) {
        remake_finish();
        return;
      }
      if ((now - remake_start_frame_) % kPutBackRetry == 0 &&
          levitate_feature().record_status() == LinkRecordStatus::Ready) {
        (void)position_feature().goto_pos_quiet(remake_spot_.x, remake_spot_.y, remake_spot_.z);
      }
      break;
  }
}

bool LankFeature::apply() noexcept {
  if (!game::game_patch_available())
    return false;
  if (remake_pending()) {
    render::post_notice("link is being made again: wait for it");
    return false;
  }
  const bool made = game::link_actor() != 0 && age_feature().current() >= 0;
  const int age = mode_chosen() == kLankModeLank
                      ? kAgeChild
                      : (mode_chosen() == kLankModeLonk ? kAgeAdult : current_map_age());
  if (mode_chosen() == applied_ && (!made || age_feature().current() == age)) {
    render::post_notice("already applied");
    return false;
  }

  applied_ = mode_chosen();
  game::game_patch_set(&g_patches[0], applied_ == kLankModeLank);
  game::game_patch_set(&g_patches[1], applied_ == kLankModeLonk);
  if (applied_ != kLankModeOff) {
    age_feature().set_override(age);
    set_override_ = true;
  } else if (set_override_) {
    age_feature().set_override(kAgeNone);
    set_override_ = false;
  }
  platform::log_printf("lank / lonk: %.*s applied", static_cast<int>(kModeNames[static_cast<usize>(applied_)].size()),
                       kModeNames[static_cast<usize>(applied_)].data());
  if (!made) {  // before a file is loaded: Link will be made with it anyway
    render::post_notice("applied: it shows when a file is loaded");
    return false;
  }
  return remake_start(age);
}

void LankFeature::on_menu(app::MenuBuilder& root) noexcept {
  if (!game::game_patch_available())
    return;  // the file hooks couldn't be put in
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("lank / lonk mode (beta)", [&](app::MenuBuilder& sub) {
      sub.choice(
             "mode", [this]() noexcept -> i32 { return mode_chosen(); },
             [this](i32 m) noexcept { mode_choose(m); }, kModeNames)
          .hint("lank: a tall child; lonk: a small adult; nothing: link as the game has him")
          .action("apply and reload", on_apply_action)
          .hint("beta, edits the game's files in memory; reloads this map with link as the mode has him")
          .back("return")
          .blank()
          .dynamic_value("", [](StringSink& out) noexcept {
            const FixedString<32> mode(app::tr(kModeNames[static_cast<usize>(g_lank.mode_applied())]));
            const FixedString<32> reloading(g_lank.remake_pending() ? app::tr(", reloading") : "");
            app::trf(out, "applied: %s%s", mode.c_str(), reloading.c_str());
          });
    });
  });
}

bool LankFeature::remote_lank(std::string_view args, StringSink& out) noexcept {
  if (iequals(args, "off") || iequals(args, "nothing")) {
    mode_choose(kLankModeOff);
    (void)apply();
    out.cat("lank=off\n");
    return true;
  }
  for (const int mode : {kLankModeLank, kLankModeLonk}) {
    if (!iequals(args, kModeNames[static_cast<usize>(mode)]))
      continue;
    mode_choose(mode_chosen() == mode ? kLankModeOff : mode);
    (void)apply();
    out.cat(kModeNames[static_cast<usize>(mode)], mode_chosen() == mode ? "=on\n" : "=off\n");
    return true;
  }
  out.cat("err: lank <off|lank|lonk>\n");
  return true;
}

}  // namespace gz::features
