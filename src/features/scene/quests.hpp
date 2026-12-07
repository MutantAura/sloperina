#pragma once

#include "app/feature.hpp"
#include "game/generated/data.h"

namespace gz::features {

class QuestsFeature final : public app::Feature {
 public:
  constexpr QuestsFeature() noexcept = default;

  std::string_view name() const noexcept override { return "quests"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, FixedString<512>& out) noexcept override;

  bool set_stage(const quest_t& quest, u32 stage_hash) noexcept;
  bool sync_on_load() noexcept;
};

QuestsFeature& quests_feature() noexcept;

}  // namespace gz::features
