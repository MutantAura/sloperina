#pragma once

#include <string_view>

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "platform/fs.hpp"

namespace gz::features {

inline constexpr std::string_view kMarkersPath = "ootgz:/sloperinaGZ/markers.txt";
inline constexpr usize kMarkersMax = 32;

// All-zero by default (hidden, not shown), so the marker list stays in .bss.
struct Marker {
  bool hidden = false;
  Vec3 pos{};
  FixedString<64> map{};
  FixedString<32> name{};
};

class MarkersFeature final : public app::Feature {
 public:
  constexpr MarkersFeature() noexcept = default;

  std::string_view name() const noexcept override { return "markers"; }
  void on_init() noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool add_marker(Vec3 pos, std::string_view map, std::string_view label,
                  bool shown = true) noexcept;
  bool remove_marker(usize i) noexcept;
  bool rename_marker(usize i, std::string_view label) noexcept;
  bool goto_marker(usize i) noexcept;
  void clear() noexcept;
  usize count() const noexcept;
  const Marker& at(usize i) const noexcept;
  Marker* at_mut(usize i) noexcept;

  // Master-compatible #-header CSV float format: <0|1>, <x.2f>, <y.2f>, <z.2f>, <map>, <name>
  bool save_file(platform::IFileSystem& fs) const noexcept;
  bool load_file(platform::IFileSystem& fs) noexcept;

  bool show_markers = true;
  bool show_beams = true;

 private:
  void auto_save() noexcept;
  void rebuild_list_page() noexcept;

  u16 list_page_id_ = 0xFFFFu;
};

MarkersFeature& markers_feature() noexcept;

}  // namespace gz::features
