#pragma once

#include <atomic>
#include <string_view>
#include <variant>

#include "app/feature.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::platform {
class IFileSystem;
}

namespace gz::features {

// Caption manager layout constants (shared with host unit tests).
namespace caption_abi {
inline constexpr usize kCapSize = 0x98;
inline constexpr usize kCapListN0 = 0x08;
inline constexpr usize kCapList0 = 0x10;
inline constexpr usize kCapListN1 = 0x48;
inline constexpr usize kCapList1 = 0x50;
inline constexpr u8 kCapEntryDone = 5;
inline constexpr usize kCapEntrySlot = 0x04;
inline constexpr usize kCapEntrySize = 0x5A0;
inline constexpr usize kCapLatest = 0x88;
inline constexpr usize kCapState = 0x8C;
inline constexpr usize kCapRequest = 0x8D;
inline constexpr usize kCapExists = 0x8E;
inline constexpr u8 kCapLoaded = 4;
inline constexpr usize kCapMqMode = 0x91;
inline constexpr u32 kReloadGiveUpFrames = 30 * kGameFps;
inline constexpr usize kLoadListList = 0x2B0;
inline constexpr u32 kHideFrames = 3;
}  // namespace caption_abi

// Game operations used by CaptionReloader: the live game's by default (kLiveCaptionOps), or a
// host test's stubs. Every entry is non-null.
struct CaptionReloadOps {
  uptr (*caption_mgr)() noexcept = nullptr;
  bool (*is_mapped)(uptr addr, usize len) noexcept = nullptr;
  void (*caption_empty)(uptr mgr) noexcept = nullptr;
  void (*caption_empty_entry)(uptr entry, i32 slot_in_list, bool mq) noexcept = nullptr;
  void (*caption_request)(uptr mgr) noexcept = nullptr;
  uptr (*find_load_list)() noexcept = nullptr;
  uptr (*find_confirm)() noexcept = nullptr;
  void (*hide_load_rows)(uptr list_obj) noexcept = nullptr;
  bool (*refresh_load_list)() noexcept = nullptr;
  bool (*on_load_screen)() noexcept = nullptr;
  bool (*game_busy)() noexcept = nullptr;
  void (*on_notice)(std::string_view msg) noexcept = nullptr;
};

extern const CaptionReloadOps kLiveCaptionOps;

class CaptionReloader {
 public:
  constexpr CaptionReloader() noexcept = default;

  // nullptr restores the live game's operations.
  void set_ops(const CaptionReloadOps* ops) noexcept { ops_ = ops ? ops : &kLiveCaptionOps; }
  void reset() noexcept;

  void request(bool changed_known = false, u32 changed_slots = 0) noexcept;
  void tick() noexcept;

  bool active() const noexcept { return !std::holds_alternative<Idle>(state_); }
  bool holding_input() const noexcept { return hold_input_; }

  // Test helper to simulate timeout expiry.
  void force_reading_frames_for_test(u32 frames) noexcept;

 private:
  struct Idle {};
  struct Waiting {};
  struct Hiding {
    u32 frames = 0;
  };
  struct Asking {};
  struct Reading {
    u32 frames = 0;
  };

  void abort_reload() noexcept;
  bool start_empty_and_ask(uptr mgr) noexcept;

  const CaptionReloadOps* ops_ = &kLiveCaptionOps;
  std::variant<Idle, Waiting, Hiding, Asking, Reading> state_{Idle{}};
  bool changed_known_ = false;
  u32 changed_slots_ = 0;
  bool in_place_ = false;
  bool hold_input_ = false;
};

class SaveBackupFeature final : public app::Feature {
 public:
  static constexpr usize kSaveBackupsKept = 100;

  constexpr SaveBackupFeature() noexcept = default;

  std::string_view name() const noexcept override { return "savebackup"; }
  const char* on_module_init(uptr main_base) noexcept override;
  void on_input(platform::InputArbitrator& arb) noexcept override;
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  void on_settings(app::SettingsVisitor& v) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  u32 commit_count() const noexcept { return commits_.load(std::memory_order_relaxed); }
  void note_commit() noexcept { commits_.fetch_add(1u, std::memory_order_relaxed); }

  // Core filesystem operations (host-testable with FakeFileSystem).
  bool mirror_now(platform::IFileSystem& fs, std::string_view src_root = "save:/",
                  std::string_view location_label = {}) noexcept;
  bool archive_now(platform::IFileSystem& fs, std::string_view custom_name = {},
                   std::string_view src_root = "save:/") noexcept;
  bool restore_from(platform::IFileSystem& fs, std::string_view src_dir,
                    std::string_view dst_root = "save:/") noexcept;
  void prune_backups(platform::IFileSystem& fs, usize keep = kSaveBackupsKept) noexcept;

  CaptionReloader& caption_reloader() noexcept { return reloader_; }

  bool auto_backup = true;
  bool backup_location = true;
  i32 backup_kinds = 0;  // 0 = all, 1 = manual only, 2 = autosave only
  bool hard_numbered = false;
  FixedString<64> archive_folder{};

 private:
  // Lists the archive folders under `dir` on browser page `page_id` as restore actions.
  void rebuild_browser(u16 page_id, std::string_view dir) noexcept;

  std::atomic<u32> commits_{0};
  u32 last_seen_commits_ = 0;
  bool internal_commit_ = false;
  CaptionReloader reloader_{};
};

SaveBackupFeature& savebackup_feature() noexcept;

}  // namespace gz::features
