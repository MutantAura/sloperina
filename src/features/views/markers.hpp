#pragma once

#include "app/feature.hpp"
#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::features {

// Where a marker is taken from.
enum class MarkSource : u8 { Hook, Freecam, Browser };

// debug > mark coordinates: magenta rings, each with a beam, at coordinates marked from the
// hookshot's hook, the free camera or the actor browser. Each is drawn at its coordinates in every
// map and keeps the map it was marked in. The list is kept in markers.txt on the SD card, written
// 30 frames after the last change.
class MarkersFeature final : public app::Feature {
 public:
  constexpr MarkersFeature() noexcept = default;

  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool remote_markers(std::string_view args, StringSink& out) noexcept;

  // A shown marker where `source` is now; false, with a notice, if there is nothing to mark there
  // or the list is full.
  bool mark(MarkSource source) noexcept;

  bool show_markers = true;
  bool show_beams = true;
};

extern constinit MarkersFeature g_markers;
inline MarkersFeature& markers_feature() noexcept { return g_markers; }

}  // namespace gz::features
