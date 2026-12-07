#pragma once

#include <atomic>

#include "app/feature.hpp"

namespace gz::features {

class SaveBackupFeature final : public app::Feature {
 public:
  constexpr SaveBackupFeature() noexcept = default;

  std::string_view name() const noexcept override { return "savebackup"; }
  const char* on_module_init(uptr main_base) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;

  u32 commit_count() const noexcept { return commits_.load(std::memory_order_relaxed); }
  void note_commit() noexcept { commits_.fetch_add(1u, std::memory_order_relaxed); }

  bool auto_backup = true;

 private:
  std::atomic<u32> commits_{0};
};

SaveBackupFeature& savebackup_feature() noexcept;

}  // namespace gz::features
