#pragma once

#include <span>
#include <string_view>

#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::platform {
struct InputArbitrator;
}

namespace gz::render {
struct CpuUiFrame;
struct TextPanel;
class Overlay3D;
}

namespace gz::app {

class SettingsVisitor;
class MenuBuilder;

// Bolt-on extension contract: every feature implements this lightweight interface
// and registers itself as a constinit static instance in features/registry.cpp.
class Feature {
 protected:
  ~Feature() = default;

 public:
  virtual std::string_view name() const noexcept = 0;

  virtual const char* on_module_init(uptr main_base) noexcept {
    (void)main_base;
    return nullptr;
  }
  virtual void on_init() noexcept {}
  virtual void on_input(platform::InputArbitrator& arb) noexcept { (void)arb; }
  virtual bool wants_world_freeze() const noexcept { return false; }
  virtual void on_frame(bool menu_open) noexcept { (void)menu_open; }
  virtual void on_frame_end() noexcept {}
  virtual void on_pause_tick() noexcept {}
  virtual void on_hud(render::TextPanel& hud) noexcept { (void)hud; }
  virtual void on_ui_frame(render::CpuUiFrame& frame) noexcept { (void)frame; }
  virtual void on_overlay(render::Overlay3D& ov) noexcept { (void)ov; }
  virtual void on_menu(MenuBuilder& root) noexcept { (void)root; }
  virtual void on_settings(SettingsVisitor& v) noexcept { (void)v; }
  virtual bool on_remote(std::string_view cmd, std::string_view args,
                         StringSink& out) noexcept {
    (void)cmd;
    (void)args;
    (void)out;
    return false;
  }
};

// Provided by src/features/registry.cpp (or empty default in minimal builds).
std::span<Feature* const> feature_registry() noexcept;

}  // namespace gz::app
