#pragma once

#include <span>
#include <string_view>

#include "core/types.hpp"

namespace gz::app {

class SettingsVisitor;
class MenuBuilder;

// Bolt-on extension contract: every feature implements this lightweight interface
// and registers itself as a constinit static instance in features/registry.cpp.
class Feature {
 public:
  virtual ~Feature() = default;
  virtual std::string_view name() const noexcept = 0;

  virtual void on_init() noexcept {}
  virtual void on_frame(bool menu_open) noexcept { (void)menu_open; }
  virtual void on_menu(MenuBuilder& root) noexcept { (void)root; }
  virtual void on_settings(SettingsVisitor& v) noexcept { (void)v; }
};

// Provided by src/features/registry.cpp (or empty default in minimal builds).
std::span<Feature* const> feature_registry() noexcept;

}  // namespace gz::app
