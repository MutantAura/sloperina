#pragma once

#include <optional>
#include <string_view>

#include "app/feature.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

class SceneFeature final : public app::Feature {
 public:
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool remote_eventskip(std::string_view args, StringSink& out) noexcept;
  bool remote_time(std::string_view args, StringSink& out) noexcept;

  // Event skip: skips the running cutscene, or ends an event with none, saying how it went; then
  // keeps asking a timeline to skip until the event is gone.
  bool skip_now() noexcept;
  // Ends the running event at once, quietly.
  bool end_now() noexcept;

  // Time of day.
  std::optional<f32> get_seconds() const noexcept;
  bool set_seconds(f32 seconds) noexcept;

  bool frozen = false;

 private:
  bool waiting_ = false;
  bool repeat_ = false;
  u32 waited_ = 0;

  f32 frozen_seconds_ = 12.0f * 3600.0f;
  bool has_frozen_ = false;
  u32 frames_ = 0;
};

extern constinit SceneFeature g_scene;
inline SceneFeature& scene_feature() noexcept { return g_scene; }

}  // namespace gz::features
