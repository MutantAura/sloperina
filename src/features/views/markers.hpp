#pragma once

#include <string_view>

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "platform/fs.hpp"

namespace gz::features {

inline constexpr std::string_view kMarkersPath = "sd:/sloperinaGZ/markers.txt";

struct Marker {
  bool shown = true;
  Vec3 pos{};
  FixedString<32> map{};
  FixedString<32> name{};
};

class MarkersFeature final : public app::Feature {
 public:
  constexpr MarkersFeature() noexcept = default;

  std::string_view name() const noexcept override { return "markers"; }
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool add_marker(Vec3 pos, std::string_view map, std::string_view label) noexcept;
  void clear() noexcept { markers_.clear(); }
  usize count() const noexcept { return markers_.size(); }
  const Marker& at(usize i) const noexcept { return markers_[i]; }

  bool save_file(platform::IFileSystem& fs) const noexcept;
  bool load_file(platform::IFileSystem& fs) noexcept;

  bool show_markers = true;
  bool show_beams = true;

 private:
  FixedVec<Marker, 32> markers_{};
};

MarkersFeature& markers_feature() noexcept;

}  // namespace gz::features
