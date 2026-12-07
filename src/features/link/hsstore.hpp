#pragma once

#include <optional>

#include "app/feature.hpp"
#include "core/math.hpp"

namespace gz::features {

struct HookshotState {
  bool active = false;
  bool stored = false;
  u8 hook_state = 0;
  Vec3 aim_pos{};
};

class HsStoreFeature final : public app::Feature {
 public:
  constexpr std::string_view name() const noexcept override { return "hsstore"; }
  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args,
                 FixedString<512>& out) noexcept override;

  std::optional<HookshotState> read_state() const noexcept;

  bool show_overlay = false;
  bool force_storage = false;

 private:
  bool prev_active_ = false;
};

HsStoreFeature& hsstore_feature() noexcept;

}  // namespace gz::features
