#pragma once

#include "app/feature.hpp"

namespace gz::features {

class TitleFeature final : public app::Feature {
 public:
  constexpr TitleFeature() noexcept = default;

  std::string_view name() const noexcept override { return "title"; }
  void on_input(platform::InputArbitrator& arb) noexcept override;
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool start() noexcept;  // false (with a notice) if it can't start
  bool active() const noexcept { return going_; }

 private:
  void stop(bool ok, std::string_view reason) noexcept;

  bool going_ = false;
  bool ended_one_ = false;
  bool loaded_ = false;
  bool set_game_over_ = false;
  u32 frames_ = 0;
  u32 event_frames_ = 0;
  u32 idle_frames_ = 0;
  u32 requests_ = 0;
  u32 menu_frames_ = 0;
  u32 gone_frames_ = 0;
  u32 reserved_frames_ = 0;
};

extern constinit TitleFeature g_title;
inline TitleFeature& title_feature() noexcept { return g_title; }

}  // namespace gz::features
