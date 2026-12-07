#pragma once

#include <array>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class FrameTraceFeature final : public app::Feature {
 public:
  constexpr FrameTraceFeature() noexcept = default;

  std::string_view name() const noexcept override { return "frametrace"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  void set_enabled(bool on) noexcept;
  void capture_one_frame() noexcept;

  bool enabled = false;

 private:
  struct TraceEvent {
    u8 kind = 0;  // 1=SetRT, 2=Draw, 3=EndRec, 4=Submit
    u8 num_colors = 0;
    u32 count = 0;
    uptr ptr = 0;
  };

  void flush_to_sd() noexcept;

  bool armed_ = false;
  u32 event_count_ = 0;
  u32 rt_count_ = 0;
  std::array<TraceEvent, 512> events_{};
};

FrameTraceFeature& frametrace_feature() noexcept;

}  // namespace gz::features
