#pragma once

#include "app/feature.hpp"

namespace gz::features {

class RagdollFeature final : public app::Feature {
 public:
  constexpr std::string_view name() const noexcept override { return "ragdoll"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args,
                 StringSink& out) noexcept override;

  bool trigger() noexcept;

  bool r3_shortcut = false;

 private:
  u32 pending_frames_ = 0;
  f32 saved_vy_ = 0.0f;
};

extern constinit RagdollFeature g_ragdoll;
inline RagdollFeature& ragdoll_feature() noexcept { return g_ragdoll; }

}  // namespace gz::features
