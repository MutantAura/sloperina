#include "features/saves/savebackup.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "platform/got.hpp"

namespace gz::features {

namespace {

using CommitFn = u32 (*)(const char*);
constinit CommitFn g_next_commit = nullptr;
constinit SaveBackupFeature g_savebackup{};

u32 hook_commit_save_data(const char* mount) {
  const u32 rc = g_next_commit ? g_next_commit(mount) : 0u;
  if (rc == 0)
    g_savebackup.note_commit();
  return rc;
}

}  // namespace

SaveBackupFeature& savebackup_feature() noexcept { return g_savebackup; }

// TODO(PORT_TODO PT-19): Audit parity with master savebackup.c (SD mirror, archives, caption refresh).
const char* SaveBackupFeature::on_module_init(uptr main_base) noexcept {
  // Hook main's GOT slot for nn::fs::CommitSaveData(const char*) without importing it directly.
  auto res = platform::got_hook<CommitFn>(main_base, "_ZN2nn2fs14CommitSaveDataEPKc",
                                          &hook_commit_save_data);
  if (!res.has_value())
    return res.error();
  g_next_commit = *res;
  return nullptr;
}

void SaveBackupFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("save / memfile management", [&](app::MenuBuilder& saves) {
    saves.submenu("save management", [&](app::MenuBuilder& sub) {
      sub.heading("automatic save archive")
          .setting_toggle("auto backup saves", auto_backup)
          .hint("automatically mirror saves to SD on commit");
    });
  });
}

void SaveBackupFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("auto_backup_saves", auto_backup);
}

}  // namespace gz::features
