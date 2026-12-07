#pragma once

#include "app/feature.hpp"

namespace gz::features {

class TitleFeature final : public app::Feature {
 public:
  constexpr TitleFeature() noexcept = default;

  std::string_view name() const noexcept override { return "title"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  void start() noexcept;
  bool active() const noexcept { return going_; }

 private:
  bool going_ = false;
  u32 frames_ = 0;
};

TitleFeature& title_feature() noexcept;

}  // namespace gz::features
