#pragma once

#include <string_view>
#include <variant>

#include "app/feature.hpp"
#include "core/state_machine.hpp"
#include "core/string.hpp"

namespace gz::features {

struct WarpTarget {
  std::string_view label;
  std::string_view map;
  std::string_view spawn;
  bool has_starter;
};

class WarpFeature final : public app::Feature {
 public:
  constexpr WarpFeature() noexcept = default;

  std::string_view name() const noexcept override { return "warps"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  void start_warp(std::string_view map, std::string_view spawn, bool has_starter = true) noexcept;
  void cancel() noexcept;

 private:
  struct Idle {};
  struct Requested {
    FixedString<64> map;
    FixedString<64> spawn;
    bool has_starter = true;
    FrameTimer timeout;
  };
  struct ArmedFallback {
    FixedString<64> map;
    FixedString<64> spawn;
    bool has_starter = true;
    FrameTimer timeout;
  };

  std::variant<Idle, Requested, ArmedFallback> state_{Idle{}};
};

WarpFeature& warp_feature() noexcept;

}  // namespace gz::features
