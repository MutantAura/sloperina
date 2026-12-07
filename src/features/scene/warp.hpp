#pragma once

#include <string_view>
#include <variant>

#include "app/feature.hpp"
#include "core/state_machine.hpp"
#include "core/string.hpp"

namespace gz::features {

class WarpFeature final : public app::Feature {
 public:
  constexpr WarpFeature() noexcept = default;

  std::string_view name() const noexcept override { return "warps"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  void start_warp(std::string_view map, std::string_view spawn, bool has_starter = true,
                  std::string_view custom_event = {}, bool silent = false) noexcept;
  void cancel() noexcept;

  bool arrival_cutscenes = false;

 private:
  struct Idle {};
  struct Requested {
    FixedString<64> map;
    FixedString<64> spawn;
    bool has_starter = true;
    bool silent = false;
    FrameTimer timeout;
  };
  struct ArmedFallback {
    FixedString<64> map;
    FixedString<64> spawn;
    bool has_starter = true;
    bool silent = false;
    FrameTimer timeout;
  };

  std::variant<Idle, Requested, ArmedFallback> state_{Idle{}};
};

WarpFeature& warp_feature() noexcept;

}  // namespace gz::features
