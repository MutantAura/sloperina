#pragma once

#include "app/feature.hpp"

namespace gz::features {

class CheatsFeature final : public app::Feature {
 public:
  constexpr CheatsFeature() noexcept = default;

  std::string_view name() const noexcept override { return "cheats"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool inf_energy = false;
  bool inf_rupees = false;
  bool inf_magic = false;
};

CheatsFeature& cheats_feature() noexcept;

}  // namespace gz::features
