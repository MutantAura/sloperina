#pragma once

#include "app/feature.hpp"

namespace gz::features {

class TimeOfDayFeature final : public app::Feature {
 public:
  constexpr TimeOfDayFeature() noexcept = default;

  std::string_view name() const noexcept override { return "time"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool set_seconds(f32 seconds) noexcept;
};

TimeOfDayFeature& timeofday_feature() noexcept;

}  // namespace gz::features
