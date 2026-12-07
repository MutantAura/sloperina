#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class VoidMapFeature final : public app::Feature {
 public:
  constexpr VoidMapFeature() noexcept = default;

  std::string_view name() const noexcept override { return "voidmap"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool shown = false;
  bool show_ground = false;
  bool show_deadly = true;
  bool show_ring = true;
  bool show_shift = true;
  bool show_areas = true;
  bool show_bounds = true;
  bool xray = false;
};

VoidMapFeature& voidmap_feature() noexcept;

}  // namespace gz::features
