#pragma once

#include <string_view>

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

class PhysDumpFeature final : public app::Feature {
 public:
  constexpr PhysDumpFeature() noexcept = default;

  std::string_view name() const noexcept override { return "physdump"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool dump(std::string_view name) noexcept;
};

PhysDumpFeature& physdump_feature() noexcept;

}  // namespace gz::features
