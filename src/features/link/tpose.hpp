#pragma once

#include "app/feature.hpp"

namespace gz::features {

class TPoseFeature final : public app::Feature {
 public:
  constexpr TPoseFeature() noexcept = default;

  std::string_view name() const noexcept override { return "tpose"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool enabled = false;
};

TPoseFeature& tpose_feature() noexcept;

}  // namespace gz::features
