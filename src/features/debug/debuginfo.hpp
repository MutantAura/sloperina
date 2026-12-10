#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

// debug > heap, pause research and log; also reserves "memory" and "flag logging" between them so
// the debug page keeps master's order.
class DebugInfoFeature final : public app::Feature {
 public:
  constexpr DebugInfoFeature() noexcept = default;

  std::string_view name() const noexcept override { return "debuginfo"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;

  // pause research > log changes: every change of the Sequence_ fields (and a few UI fields) goes
  // to the log, also with the menu closed.
  bool pause_log = false;
};

DebugInfoFeature& debuginfo_feature() noexcept;

}  // namespace gz::features
