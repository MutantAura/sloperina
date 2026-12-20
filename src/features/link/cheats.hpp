#pragma once

#include <array>

#include "app/feature.hpp"

namespace gz::features {

enum class Cheat : u8 {
  Energy = 0,
  Rupees,
  Magic,
  DekuSticks,
  DekuNuts,
  DekuSeeds,
  Bombs,
  Arrows,
  Bombchus,
  MagicBeans,
  Speed2x,
  WalkThroughWalls,
  ScrubSeeds,
  MuteBgm,
  Count,
};

inline constexpr usize kCheatCount = std::to_underlying(Cheat::Count);

class CheatsFeature final : public app::Feature {
 public:
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool remote_cheat(std::string_view args, StringSink& out) noexcept;

  auto& enabled(this auto& self, Cheat c) noexcept { return self.flags_[std::to_underlying(c)]; }

  bool& inf_energy = flags_[std::to_underlying(Cheat::Energy)];

 private:
  void apply_bgm_mute() noexcept;

  std::array<bool, kCheatCount> flags_{};
  i8 bgm_applied_ = -1;
};

extern constinit CheatsFeature g_cheats;
inline CheatsFeature& cheats_feature() noexcept { return g_cheats; }

}  // namespace gz::features
