#include "features/saves/savebackup.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "platform/got.hpp"

namespace gz::features {

namespace {

using CommitFn = u32 (*)(const char*);
constinit void* g_next_commit = nullptr;
constinit SaveBackupFeature g_savebackup{};

void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

u32 hook_commit_save_data(const char* mount) {
  const u32 rc = g_next_commit ? reinterpret_cast<CommitFn>(g_next_commit)(mount) : 0u;
  if (rc == 0)
    g_savebackup.note_commit();
  return rc;
}

}  // namespace

SaveBackupFeature& savebackup_feature() noexcept { return g_savebackup; }

const char* SaveBackupFeature::hook_game(uptr main_base) noexcept {
  // Hook main's GOT slot for nn::fs::CommitSaveData(const char*) without importing it directly.
  return platform::got_hook(main_base, "_ZN2nn2fs14CommitSaveDataEPKc",
                            reinterpret_cast<void*>(&hook_commit_save_data), nullptr,
                            &g_next_commit);
}

void SaveBackupFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("save / memfile management", [&](app::MenuBuilder& saves) {
    saves.submenu("save management", [&](app::MenuBuilder& sub) {
      sub.heading("automatic save archive")
          .toggle("auto backup saves", auto_backup, mark_dirty)
          .hint("automatically mirror saves to SD on commit");
    });
  });
}

void SaveBackupFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("auto_backup_saves", auto_backup);
}

}  // namespace gz::features
