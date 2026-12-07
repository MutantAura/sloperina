#pragma once

#include "app/feature.hpp"
#include "core/containers.hpp"
#include "core/math.hpp"
#include "core/types.hpp"

namespace gz::features {

struct TrailSample {
  Vec3 pos{};
  Vec3 vel{};
  bool bounce = false;
};

class TrailFeature final : public app::Feature {
 public:
  constexpr TrailFeature() noexcept = default;

  std::string_view name() const noexcept override { return "trail"; }
  void on_frame(bool menu_open) noexcept override;
  void on_overlay(render::Overlay3D& ov) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  void record_sample(Vec3 pos, Vec3 vel = {}) noexcept;
  void clear() noexcept {
    samples_.clear();
    has_prev_ = false;
  }
  usize sample_count() const noexcept { return samples_.size(); }

  bool shown = false;
  bool xray = false;
  u64 tracked_instance_id = 0;

 private:
  RingBuf<TrailSample, 1440> samples_{};
  Vec3 prev_vel_{};
  bool has_prev_ = false;
};

TrailFeature& trail_feature() noexcept;

}  // namespace gz::features
