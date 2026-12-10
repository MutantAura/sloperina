#pragma once

#include <string_view>

#include "app/feature.hpp"

namespace gz::features {

class PhysDumpFeature final : public app::Feature {
 public:
  constexpr PhysDumpFeature() noexcept = default;

  std::string_view name() const noexcept override { return "physdump"; }
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool dump(std::string_view name) noexcept;
};

extern constinit PhysDumpFeature g_physdump;
inline PhysDumpFeature& physdump_feature() noexcept { return g_physdump; }

}  // namespace gz::features
