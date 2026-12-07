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

struct Marker {
  bool shown = true;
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
  void clear() noexcept { markers_.clear(); }
  usize count() const noexcept { return markers_.size(); }
  const Marker& at(usize i) const noexcept { return markers_[i]; }
  Marker* at_mut(usize i) noexcept { return i < markers_.size() ? &markers_[i] : nullptr; }

  // Master-compatible #-header CSV float format: <0|1>, <x.2f>, <y.2f>, <z.2f>, <map>, <name>
  bool save_file(platform::IFileSystem& fs) const noexcept;
  bool load_file(platform::IFileSystem& fs) noexcept;

  bool show_markers = true;
  bool show_beams = true;

 private:
  void auto_save() noexcept;
  void rebuild_list_page() noexcept;
  void rebuild_edit_page(usize idx) noexcept;

  FixedVec<Marker, kMarkersMax> markers_{};
  u16 list_page_id_ = 0xFFFFu;
  u16 edit_page_id_ = 0xFFFFu;
  usize edit_idx_ = 0;
};

MarkersFeature& markers_feature() noexcept;

}  // namespace gz::features
