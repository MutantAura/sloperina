#pragma once

#include "app/feature.hpp"

namespace gz::features {

class EventSkipFeature final : public app::Feature {
 public:
  constexpr EventSkipFeature() noexcept = default;

  std::string_view name() const noexcept override { return "eventskip"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool skip_now() noexcept;

 private:
  bool waiting_ = false;
  bool repeat_ = false;
  u32 waited_ = 0;
};

EventSkipFeature& eventskip_feature() noexcept;

}  // namespace gz::features
