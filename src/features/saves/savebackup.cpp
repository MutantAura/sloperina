#include "features/saves/savebackup.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"

namespace gz::features {

namespace {
constinit SaveBackupFeature g_savebackup{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }
}  // namespace

SaveBackupFeature& savebackup_feature() noexcept { return g_savebackup; }

void SaveBackupFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("saves", [&](app::MenuBuilder& sub) {
    sub.toggle("auto backup saves", auto_backup, mark_dirty);
  });
}

void SaveBackupFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("auto_backup_saves", auto_backup);
}

}  // namespace gz::features
