#pragma once

#include <span>
#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::render {
struct TextPanel;
class Overlay3D;
}

namespace gz::app {

class SettingsVisitor;
class MenuBuilder;

// Bolt-on extension contract: every feature implements this lightweight interface
// and registers itself as a constinit static instance in features/registry.cpp.
class Feature {
 public:
  // TODO(PORT_TODO PT-01): Make destructor protected & non-virtual (never deleted via Feature*).
  virtual ~Feature() = default;
  virtual std::string_view name() const noexcept = 0;

  // TODO(PORT_TODO PT-10): Add virtual const char* on_module_init(uptr main_base) noexcept {}
  // so app/runtime.cpp can install feature GOT hooks without including features/ headers.
  virtual void on_init() noexcept {}
  virtual void on_frame(bool menu_open) noexcept { (void)menu_open; }
  virtual void on_hud(render::TextPanel& hud) noexcept { (void)hud; }
  virtual void on_overlay(render::Overlay3D& ov) noexcept { (void)ov; }
  virtual void on_menu(MenuBuilder& root) noexcept { (void)root; }
  virtual void on_settings(SettingsVisitor& v) noexcept { (void)v; }
  // TODO(PORT_TODO PT-08): Accept a capacity-agnostic StringSink& instead of FixedString<512>&.
  virtual bool on_remote(std::string_view cmd, std::string_view args,
                         FixedString<512>& out) noexcept {
    (void)cmd;
    (void)args;
    (void)out;
    return false;
  }
};

// Provided by src/features/registry.cpp (or empty default in minimal builds).
std::span<Feature* const> feature_registry() noexcept;

}  // namespace gz::app
