#pragma once

#include <array>
#include <optional>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

// Interaction ranges (FINDINGS 9.37): where Link can talk to or act on the actors near him, drawn on
// the ground round each.
class InteractViewFeature final : public app::Feature {
 public:
  // kRadius: where A works; kZTarget: the further reach while Z-targeting; kBreak: where each holds
  // to once taken up (dashed); kDoor: a swinging door's held-open half disc.
  enum Part : u8 { kRadius, kZTarget, kBreak, kDoor, kParts };

  constexpr InteractViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "interactview"; }
  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  // An actor Link can talk to or act on (the game's files say so), and which parts it has.
  bool has(uptr actor) const noexcept;
  bool has_part(uptr actor, Part part) const noexcept;
  bool is_door(uptr actor) const noexcept;
  // Each actor's own switches (the actor browser's options), forgotten when it goes.
  bool own(uptr actor, Part part) const noexcept;
  void toggle(uptr actor, Part part) noexcept;
  // The menu's switch is on, or an actor's own.
  bool active() const noexcept;
  // "talk", "check, open door": what A does near it.
  void actions(uptr actor, StringSink& out) const noexcept;
  // "talk radius", "z-target talk", "target break line"...: by its first action.
  void part_label(uptr actor, Part part, StringSink& out) const noexcept;

  // "6 near   A: Npc_Foo", "nothing to talk to near", "off".
  void status_text(StringSink& out) const noexcept;

  // Live swinging door close timer & address (used by W_DOOR_CLOSE watch).
  std::optional<f32> door_close_timer() const noexcept;
  std::optional<uptr> door_close_address() const noexcept;

  bool shown = false;
  std::array<bool, kParts> parts = {true, true, true, true};
  bool xray = false;
};

InteractViewFeature& interactview_feature() noexcept;

}  // namespace gz::features
