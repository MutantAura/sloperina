#pragma once

#include "app/feature.hpp"

namespace gz::features {

class AgeFeature final : public app::Feature {
 public:
  constexpr AgeFeature() noexcept = default;

  std::string_view name() const noexcept override { return "age"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  void set_child(bool child) noexcept;
  void reload_scene() noexcept;
};

AgeFeature& age_feature() noexcept;

}  // namespace gz::features
