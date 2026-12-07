#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

enum class HitViewMode : i32 {
  Off = 0,
  Outline = 1,
  Fill = 2,
};

class HitViewFeature final : public app::Feature {
 public:
  constexpr HitViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "hitview"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  i32 mode = 0;  // 0=off, 1=outline, 2=fill
  bool link_only = false;
  bool xray = false;
};

HitViewFeature& hitview_feature() noexcept;

}  // namespace gz::features
