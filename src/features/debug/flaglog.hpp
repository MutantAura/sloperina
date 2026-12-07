#pragma once

#include <array>

#include "app/feature.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

class FlagLogFeature final : public app::Feature {
 public:
  constexpr FlagLogFeature() noexcept = default;

  std::string_view name() const noexcept override { return "flaglog"; }
  void on_frame(bool menu_open) noexcept override;
  void on_frame_end() noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& s) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool enabled = false;
  bool log_player_status = false;
  bool log_story = false;

 private:
  void diff_and_log(std::string_view source) noexcept;

  bool primed_ = false;
  std::array<u32, 256> last_vals_{};
  FixedString<64> last_map_{};
};

FlagLogFeature& flaglog_feature() noexcept;

}  // namespace gz::features
