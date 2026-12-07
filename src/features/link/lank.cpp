#include "features/link/lank.hpp"

#include <array>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "features/link/remake.hpp"
#include "game/game_patch.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/log.hpp"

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

bool string_at(std::span<const u8> data, usize at, std::string_view s) noexcept {
  const usize n = s.size() + 1;
  if (at > data.size() || n > data.size() - at)
    return false;
  for (usize i = 0; i < s.size(); ++i) {
    if (data[at + i] != static_cast<u8>(s[i]))
      return false;
  }
  return data[at + s.size()] == 0;
}

bool same_prefix(const u8* p, std::string_view prefix) noexcept {
  for (usize i = 0; i < kPrefixLen; ++i) {
    if (p[i] != static_cast<u8>(prefix[i]))
      return false;
  }
  return true;
}

bool shared_name_at(std::span<const u8> data, usize at) noexcept {
  if (at > data.size() || data.size() - at < kPrefixLen)
    return false;
  if (!same_prefix(data.data() + at, kChildPrefix) &&
      !same_prefix(data.data() + at, kAdultPrefix)) {
    return false;
  }
  for (std::string_view suffix : kSharedSets) {
    if (string_at(data, at + kPrefixLen, suffix))
      return true;
  }
  return false;
}

i32 fix_lank_patch(const game::GamePatch& patch, std::span<u8> data, bool on) noexcept {
  return lank_swap_names(data, static_cast<int>(patch.user), on);
}

constinit std::array<game::GamePatch, 2> g_patches = {{
    {
        "content:/Pack/Actor/Player_Child.pack.zs",
        "Component/AnimationParam/Player_Child.engine__component__AnimationParam.bgyml",
        fix_lank_patch,
        kAnchor,
        128,
        320,
        1u << 20,
        kLankChild,
        false,
        false,
        {},
    },
    {
        "content:/Pack/Actor/Player_Adult.pack.zs",
        "Component/AnimationParam/Player.engine__component__AnimationParam.bgyml",
        fix_lank_patch,
        kAnchor,
        128,
        320,
        1u << 20,
        kLankAdult,
        false,
        false,
        {},
    },
}};

constinit LankFeature g_lank{};

int current_map_age() noexcept {
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto map = gd->get_str(game::field::kCurrentMap); map.has_value()) {
      const std::string_view mv = map->view();
      if (mv.find("_Child") != std::string_view::npos)
        return kAgeChild;
      if (mv.find("_Adult") != std::string_view::npos)
        return kAgeAdult;
    }
  }
  return age_feature().current();
}

void on_apply_action(void*) noexcept {
  if (g_lank.apply())
    app::menu_system().set_open(false);
}

}  // namespace

usize build_zstd_stored_frame(std::span<const u8> payload, std::span<u8> out) noexcept {
  constexpr usize kBlockMax = 128u * 1024u;
  const usize blocks = payload.empty() ? 1u : (payload.size() + kBlockMax - 1u) / kBlockMax;
  const usize total = 4u + 1u + 8u + blocks * 3u + payload.size();
  if (out.size() < total)
    return 0;

  usize at = 0;
  out[at++] = 0x28;
  out[at++] = 0xB5;
  out[at++] = 0x2F;
  out[at++] = 0xFD;
  out[at++] = 0xE0;
  const u64 sz = payload.size();
  for (int i = 0; i < 8; ++i)
    out[at++] = static_cast<u8>((sz >> (i * 8)) & 0xFFu);

  usize off = 0;
  for (usize b = 0; b < blocks; ++b) {
    const usize remain = payload.size() - off;
    const usize chunk = remain > kBlockMax ? kBlockMax : remain;
    const u32 last = (b + 1 == blocks) ? 1u : 0u;
    const u32 hdr = last | (static_cast<u32>(chunk) << 3);
    out[at++] = static_cast<u8>(hdr & 0xFFu);
    out[at++] = static_cast<u8>((hdr >> 8) & 0xFFu);
    out[at++] = static_cast<u8>((hdr >> 16) & 0xFFu);
    if (chunk > 0) {
      std::memcpy(out.data() + at, payload.data() + off, chunk);
      at += chunk;
      off += chunk;
    }
  }
  return at;
}

i32 lank_swap_names(std::span<u8> data, int age, bool on) noexcept {
  usize key = 0;
  while (key < data.size() && !string_at(data, key, kKey))
    ++key;
  if (key >= data.size())
    return -1;

  std::array<usize, 2 * kSharedSets.size()> names{};
  usize n = 0;
  bool adult_list = false;
  for (usize at = key + kKey.size() + 1; at < data.size(); ++at) {
    if (data[at - 1] != 0)
      continue;
    if (shared_name_at(data, at)) {
      if (n == names.size())
        return -1;
      names[n++] = at;
    }
    for (std::string_view a : kAdultOnly)
      adult_list = adult_list || string_at(data, at, a);
  }
  if (n != kSharedSets.size() || (adult_list ? kLankAdult : kLankChild) != age)
    return -1;

  const std::string_view want = ((age == kLankChild) == on) ? kAdultPrefix : kChildPrefix;
  i32 changed = 0;
  for (usize i = 0; i < n; ++i) {
    if (!same_prefix(data.data() + names[i], want)) {
      std::memcpy(data.data() + names[i], want.data(), kPrefixLen);
      ++changed;
    }
  }
  return changed;
}

LankFeature& lank_feature() noexcept { return g_lank; }

void LankFeature::on_init() noexcept {
  if (registered_)
    return;
  registered_ = true;
  (void)game::game_patch_add(&g_patches[0]);
  (void)game::game_patch_add(&g_patches[1]);
}

void LankFeature::mode_choose(int mode) noexcept {
  if (mode >= kLankModeOff && mode <= kLankModeLonk) {
    chosen_ = mode;
    lank_enabled = (mode == kLankModeLank);
    lonk_enabled = (mode == kLankModeLonk);
  }
}

bool LankFeature::apply() noexcept {
  if (!game::game_patch_available())
    return false;
  if (remake_feature().pending()) {
    platform::log_raw("lank: remake already pending");
    return false;
  }
  const bool made = game::link_actor() != 0 && age_feature().current() >= 0;
  const int age = chosen_ == kLankModeLank
                      ? kAgeChild
                      : (chosen_ == kLankModeLonk ? kAgeAdult : current_map_age());
  if (chosen_ == applied_ && (!made || age_feature().current() == age))
    return false;

  applied_ = chosen_;
  game::game_patch_set(&g_patches[0], applied_ == kLankModeLank);
  game::game_patch_set(&g_patches[1], applied_ == kLankModeLonk);
  if (applied_ != kLankModeOff) {
    age_feature().set_override(age);
    set_override_ = true;
  } else if (set_override_) {
    age_feature().set_override(kAgeNone);
    set_override_ = false;
  }
  if (!made)
    return false;
  return remake_feature().start(age);
}

void LankFeature::on_frame(bool /*menu_open*/) noexcept {
  game::game_patch_frame();
}

void LankFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("lank / lonk mode (beta)", [&](app::MenuBuilder& sub) {
      sub.choice("mode", chosen_, kModeNames,
                 [this]() noexcept { mode_choose(chosen_); })
          .hint("lank: a tall child; lonk: a small adult; nothing: link as the game has him")
          .action("apply and reload", on_apply_action)
          .hint("apply the chosen mode and reload the map")
          .back("return")
          .dynamic_value(
              "applied",
              [](void*, StringSink& out) noexcept {
                out.append(kModeNames[static_cast<usize>(g_lank.mode_applied())]);
                if (remake_feature().pending())
                  out.append(", reloading");
              },
              nullptr, false)
          .footer_rows(1);
    });
  });
}

void LankFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("lank", lank_enabled);
  v.visit("lonk", lonk_enabled);
}

bool LankFeature::on_remote(std::string_view cmd, std::string_view args,
                            StringSink& out) noexcept {
  if (!iequals(cmd, "lank"))
    return false;
  if (iequals(args, "off") || iequals(args, "nothing")) {
    mode_choose(kLankModeOff);
    (void)apply();
    out.append("lank=off\n");
    return true;
  }
  if (iequals(args, "lank")) {
    mode_choose(chosen_ == kLankModeLank ? kLankModeOff : kLankModeLank);
    (void)apply();
    out.append(chosen_ == kLankModeLank ? "lank=on\n" : "lank=off\n");
    return true;
  }
  if (iequals(args, "lonk")) {
    mode_choose(chosen_ == kLankModeLonk ? kLankModeOff : kLankModeLonk);
    (void)apply();
    out.append(chosen_ == kLankModeLonk ? "lonk=on\n" : "lonk=off\n");
    return true;
  }
  out.append("err: lank <off|lank|lonk>\n");
  return true;
}

}  // namespace gz::features
