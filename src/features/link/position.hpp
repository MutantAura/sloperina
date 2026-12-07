#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"

namespace gz::features {

class PositionFeature final : public app::Feature {
 public:
  constexpr PositionFeature() noexcept = default;

  std::string_view name() const noexcept override { return "position"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  void save_now() noexcept;
  bool load_now() noexcept;
  bool has_saved() const noexcept { return saved_; }
  Vec3 saved_pos() const noexcept { return saved_pos_; }

 private:
  Vec3 saved_pos_{};
  bool saved_ = false;
};

PositionFeature& position_feature() noexcept;

}  // namespace gz::features
