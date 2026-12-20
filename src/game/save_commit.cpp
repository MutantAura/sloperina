#include "game/save_commit.hpp"

#include "platform/fs.hpp"
#include "platform/got.hpp"

namespace gz::game {

namespace {

using CommitFn = u32 (*)(const char* mount);

constinit CommitFn g_next_commit_save = nullptr;  // what each wrapper calls (got_hook)
constinit CommitFn g_next_commit = nullptr;
constinit CommitFn g_sdk_commit_save = nullptr;  // the restore's commits
constinit SaveCommitHook g_hook = nullptr;

template <CommitFn* Next>
u32 commit_wrap(const char* mount) {
  const u32 r = (*Next)(mount);
  if (r == 0 && g_hook)
    g_hook(mount);
  return r;
}

}  // namespace

const char* hook_game_save_commits(uptr main_base, SaveCommitHook hook) noexcept {
  const uptr sdk = platform::sdk_module();
  if (!sdk)
    return "sdk module not found";  // not menu text
  if (!platform::sd_fs().init_directory_api())
    return "nn::fs directory functions not found in the sdk";  // not menu text
  g_hook = hook;
  const auto hook_one = [&](const char* sym, CommitFn wrap, CommitFn& next, const char* missing) {
    CommitFn orig = nullptr;
    return platform::resolve_export(sdk, sym, orig)
               ? platform::got_hook<CommitFn>(main_base, sym, wrap, next, orig)
               : missing;
  };
  platform::resolve_export(sdk, "_ZN2nn2fs14CommitSaveDataEPKc", g_sdk_commit_save);
  const char* e1 = hook_one("_ZN2nn2fs14CommitSaveDataEPKc", &commit_wrap<&g_next_commit_save>,
                            g_next_commit_save, "CommitSaveData not in the sdk");  // not menu text
  const char* e2 = hook_one("_ZN2nn2fs6CommitEPKc", &commit_wrap<&g_next_commit>, g_next_commit,
                            "Commit not in the sdk");  // not menu text
  return e1 && e2 ? e1 : nullptr;
}

u32 sdk_commit_save_data(const char* mount) noexcept {
  return g_sdk_commit_save ? g_sdk_commit_save(mount) : 1u;
}

bool sdk_commit_save_data_found() noexcept { return g_sdk_commit_save != nullptr; }

}  // namespace gz::game
