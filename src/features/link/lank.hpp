#pragma once

#include <span>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

// Builds a valid uncompressed (raw-block) Zstd frame wrapping `payload` into `out`.
// Returns the number of bytes written, or 0 if `out` is too small.
usize build_zstd_stored_frame(std::span<const u8> payload, std::span<u8> out) noexcept;

class LankFeature final : public app::Feature {
 public:
  constexpr std::string_view name() const noexcept override { return "lank"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args,
                 FixedString<512>& out) noexcept override;

  bool lank_enabled = false;
  bool lonk_enabled = false;
};

LankFeature& lank_feature() noexcept;

}  // namespace gz::features
