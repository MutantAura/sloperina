#pragma once

#include "app/feature.hpp"

namespace gz::features {

class SaveBackupFeature final : public app::Feature {
 public:
  constexpr SaveBackupFeature() noexcept = default;

  std::string_view name() const noexcept override { return "savebackup"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;

  bool auto_backup = true;
};

SaveBackupFeature& savebackup_feature() noexcept;

}  // namespace gz::features
