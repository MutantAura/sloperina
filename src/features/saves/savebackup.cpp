#include "features/saves/savebackup.hpp"

#include <array>
#include <cstdio>
#include <cstring>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "core/alloc.hpp"
#include "core/state_machine.hpp"
#include "core/string.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/nav_state.hpp"
#include "game/pouch.hpp"
#include "platform/fs.hpp"
#include "platform/got.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "platform/time.hpp"

namespace gz::features {

namespace {

using CommitFn = u32 (*)(const char*);
constinit CommitFn g_next_commit = nullptr;
constinit SaveBackupFeature g_savebackup{};

constexpr std::string_view kBackupsRoot = "ootgz:/sloperinaGZ/save-backups";
constexpr std::string_view kArchivesRoot = "ootgz:/sloperinaGZ/save-archives";
constexpr std::array<std::string_view, 3> kBackupKindLabels = {
    {"all saves", "manual only", "autosave only"}};

u32 hook_commit_save_data(const char* mount) {
  const u32 rc = g_next_commit ? g_next_commit(mount) : 0u;
  if (rc == 0 && mount && std::string_view(mount) == "save")
    g_savebackup.note_commit();
  return rc;
}

bool copy_file_chunked(platform::IFileSystem& fs, std::string_view src,
                       std::string_view dst) noexcept {
  auto in = fs.open_file(src, platform::OpenMode::Read);
  if (!in.has_value())
    return false;
  platform::ScopedFile sf_in(fs, *in);
  auto sz = fs.file_size(*in);
  if (!sz.has_value())
    return false;

  (void)fs.delete_file(dst);
  if (!fs.create_file(dst, *sz).has_value())
    return false;
  auto out = fs.open_file(dst, platform::OpenMode::Write);
  if (!out.has_value())
    return false;
  platform::ScopedFile sf_out(fs, *out);

  constexpr usize kChunk = 16u * 1024u;
  GameBuf buf = GameBuf::alloc(kChunk);
  if (!buf)
    return false;

  i64 off = 0;
  while (off < *sz) {
    const usize want = static_cast<usize>((*sz - off) > static_cast<i64>(kChunk) ? kChunk
                                                                                 : (*sz - off));
    auto got = fs.read_at(*in, off, {buf.data(), want});
    if (!got.has_value() || *got == 0)
      return false;
    if (!fs.write_at(*out, off, {buf.data(), *got}).has_value())
      return false;
    off += *got;
  }
  return true;
}

bool files_equal(platform::IFileSystem& fs, std::string_view a, std::string_view b) noexcept {
  auto fa = fs.open_file(a, platform::OpenMode::Read);
  auto fb = fs.open_file(b, platform::OpenMode::Read);
  if (!fa.has_value() && !fb.has_value())
    return true;
  if (!fa.has_value() || !fb.has_value()) {
    if (fa.has_value())
      fs.close_file(*fa);
    if (fb.has_value())
      fs.close_file(*fb);
    return false;
  }
  platform::ScopedFile sfa(fs, *fa);
  platform::ScopedFile sfb(fs, *fb);
  auto sza = fs.file_size(*fa);
  auto szb = fs.file_size(*fb);
  if (!sza.has_value() || !szb.has_value() || *sza != *szb)
    return false;

  constexpr usize kChunk = 4096;
  u8 ba[kChunk];
  u8 bb[kChunk];
  i64 off = 0;
  while (off < *sza) {
    const usize want = static_cast<usize>((*sza - off) > static_cast<i64>(kChunk) ? kChunk
                                                                                  : (*sza - off));
    auto ra = fs.read_at(*fa, off, {ba, want});
    auto rb = fs.read_at(*fb, off, {bb, want});
    if (!ra.has_value() || !rb.has_value() || *ra != want || *rb != want)
      return false;
    if (std::memcmp(ba, bb, want) != 0)
      return false;
    off += want;
  }
  return true;
}

void join_path(FixedString<256>& out, std::string_view base, std::string_view child) noexcept {
  out.clear();
  auto s = out.sink();
  s.append(base);
  if (!base.empty() && base.back() != '/')
    s.push_back('/');
  s.append(child);
}

bool copy_tree(platform::IFileSystem& fs, std::string_view src_dir, std::string_view dst_dir,
               bool skip_options, bool commit_each, int depth = 0) noexcept {
  if (depth > 4)
    return false;
  (void)fs.create_dir(dst_dir);
  auto dh = fs.open_dir(src_dir, platform::OpenDirMode::All);
  if (!dh.has_value())
    return false;
  platform::ScopedDir sd(fs, *dh);

  bool ok = true;
  platform::DirEntry entry{};
  while (true) {
    auto n = fs.read_dir(*dh, {&entry, 1});
    if (!n.has_value() || *n == 0)
      break;
    const std::string_view name = entry.name_view();
    if (name.empty() || name == "." || name == "..")
      continue;
    if (skip_options && iequals(name, "option.sav"))
      continue;

    FixedString<256> sp{};
    FixedString<256> dp{};
    join_path(sp, src_dir, name);
    join_path(dp, dst_dir, name);
    if (entry.type == platform::DirEntryType::Directory) {
      ok = copy_tree(fs, sp.view(), dp.view(), skip_options, commit_each, depth + 1) && ok;
    } else {
      if (!copy_file_chunked(fs, sp.view(), dp.view()))
        ok = false;
      else if (commit_each && g_next_commit)
        (void)g_next_commit("save");
    }
  }
  return ok;
}

void format_timestamp(FixedString<32>& out) noexcept {
  const auto cal = platform::now_calendar();
  char buf[32]{};
  if (cal.has_value() && cal->year >= 2000) {
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d_%02d-%02d-%02d", cal->year, cal->month,
                  cal->day, cal->hour, cal->minute, cal->second);
  } else {
    const u64 ms = platform::monotonic_ms();
    std::snprintf(buf, sizeof(buf), "0000-00-00_%09llu", static_cast<unsigned long long>(ms));
  }
  out.assign(buf);
}

u32 compute_changed_caption_slots(platform::IFileSystem& fs, std::string_view src_dir,
                                  std::string_view dst_root) noexcept {
  u32 mask = 0;
  for (u32 slot = 0; slot < 12; ++slot) {
    char rel[32]{};
    std::snprintf(rel, sizeof(rel), "slot_%02u/caption.sav", slot);
    FixedString<256> sa{};
    FixedString<256> sb{};
    join_path(sa, src_dir, rel);
    join_path(sb, dst_root, rel);
    if (!files_equal(fs, sa.view(), sb.view()))
      mask |= (1u << slot);
  }
  return mask;
}

// Default live-game caption operations.
uptr live_caption_mgr() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->caption_mgr_ptr)
    return 0;
  auto p = env.main_ptr<uptr>(env.build->caption_mgr_ptr).read();
  return (p.has_value() && *p >= 0x1000u) ? *p : 0;
}

bool live_is_mapped(uptr addr, usize len) noexcept {
  const auto env = game::active_env();
  return env.mem != nullptr && addr >= 0x1000u &&
         env.mem->is_mapped(addr, len, platform::MemPerm::ReadWrite);
}

void live_caption_empty(uptr mgr) noexcept {
  const auto env = game::active_env();
  if (env.valid() && env.build->caption_empty)
    game::call_game<void(uptr)>(env.main_base, env.build->caption_empty, mgr);
}

void live_caption_empty_entry(uptr entry, i32 slot_in_list, bool mq) noexcept {
  const auto env = game::active_env();
  if (env.valid() && env.build->caption_empty_entry)
    game::call_game<void(uptr, i32, bool)>(env.main_base, env.build->caption_empty_entry, entry,
                                           slot_in_list, mq);
}

void live_caption_request(uptr mgr) noexcept {
  const auto env = game::active_env();
  if (env.valid() && env.build->caption_request)
    game::call_game<void(uptr)>(env.main_base, env.build->caption_request, mgr);
}

uptr live_find_load_list() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->vt_load_list)
    return 0;
  return game::ui_find_screen(env.build->vt_load_list);
}

uptr live_find_confirm() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->vt_save_load_confirm)
    return 0;
  return game::ui_find_screen(env.build->vt_save_load_confirm);
}

void live_hide_load_rows(uptr list_obj) noexcept {
  const auto env = game::active_env();
  if (env.valid() && env.build->load_list_hide_rows)
    game::call_game<void(uptr)>(env.main_base, env.build->load_list_hide_rows, list_obj);
}

bool live_refresh_load_list() noexcept {
  const auto env = game::active_env();
  if (!env.valid() || !env.build->vt_load_list)
    return false;
  return game::ui_refresh_now(env.build->vt_load_list);
}

bool live_on_load_screen() noexcept {
  auto gd = game::active_gamedata();
  return gd.has_value() && gd->menu_screen_name() == "Load";
}

bool live_game_busy() noexcept {
  auto gd = game::active_gamedata();
  return gd.has_value() && gd->get_bool(game::field::kIsLoadingBanc).value_or(false);
}

}  // namespace

// -----------------------------------------------------------------------------
// CaptionReloader
// -----------------------------------------------------------------------------

void CaptionReloader::reset() noexcept {
  state_ = Idle{};
  changed_known_ = false;
  changed_slots_ = 0;
  in_place_ = false;
  hold_input_ = false;
}

void CaptionReloader::request(bool changed_known, u32 changed_slots) noexcept {
  if (changed_known && changed_slots == 0) {
    reset();
    return;
  }
  changed_known_ = changed_known;
  changed_slots_ = changed_slots;
  in_place_ = false;
  state_ = Waiting{};
}

void CaptionReloader::force_reading_frames_for_test(u32 frames) noexcept {
  state_ = Reading{frames};
  hold_input_ = true;
}

void CaptionReloader::abort_reload() noexcept {
  state_ = Idle{};
  hold_input_ = false;
  in_place_ = false;
}

bool CaptionReloader::start_empty_and_ask(uptr mgr) noexcept {
  auto is_mapped = [&](uptr a, usize n) noexcept {
    return ops_ && ops_->is_mapped ? ops_->is_mapped(a, n) : live_is_mapped(a, n);
  };
  if (!is_mapped(mgr, caption_abi::kCapSize)) {
    abort_reload();
    return false;
  }
  auto* m = reinterpret_cast<u8*>(mgr);
  const u8 saved_mq = m[caption_abi::kCapMqMode];

  bool partial_done = false;
  if (changed_known_ && changed_slots_ != 0) {
    bool lists_ok = true;
    for (int l = 0; l < 2 && lists_ok; ++l) {
      i32 n = 0;
      uptr list_ptr = 0;
      std::memcpy(&n, m + (l ? caption_abi::kCapListN1 : caption_abi::kCapListN0), 4);
      std::memcpy(&list_ptr, m + (l ? caption_abi::kCapList1 : caption_abi::kCapList0), 8);
      if (n < 6 || !is_mapped(list_ptr, 6u * 8u)) {
        lists_ok = false;
        break;
      }
      for (int i = 0; i < 6; ++i) {
        if ((changed_slots_ & (1u << (l * 6 + i))) == 0)
          continue;
        uptr entry = 0;
        std::memcpy(&entry, reinterpret_cast<const u8*>(list_ptr) + static_cast<usize>(i) * 8u, 8);
        if (!is_mapped(entry, caption_abi::kCapEntrySize)) {
          lists_ok = false;
          break;
        }
        if (ops_ && ops_->caption_empty_entry)
          ops_->caption_empty_entry(entry, i, l != 0);
        else
          live_caption_empty_entry(entry, i, l != 0);
      }
    }
    if (lists_ok) {
      m[caption_abi::kCapState] = 0;
      partial_done = true;
    }
  }

  if (!partial_done) {
    if (ops_ && ops_->caption_empty)
      ops_->caption_empty(mgr);
    else
      live_caption_empty(mgr);
  }

  // Restore MQ mode (1.0.0 caption_empty clears it) and reset latest slot to -1.
  m[caption_abi::kCapMqMode] = saved_mq;
  const i32 latest = -1;
  std::memcpy(m + caption_abi::kCapLatest, &latest, 4);

  if (ops_ && ops_->caption_request)
    ops_->caption_request(mgr);
  else
    live_caption_request(mgr);

  if ((m[caption_abi::kCapRequest] & 1u) != 0)
    state_ = Reading{0};
  else
    state_ = Asking{};
  return true;
}

void CaptionReloader::tick() noexcept {
  if (!active())
    return;

  auto get_mgr = [&]() noexcept {
    return ops_ && ops_->caption_mgr ? ops_->caption_mgr() : live_caption_mgr();
  };
  auto is_mapped = [&](uptr a, usize n) noexcept {
    return ops_ && ops_->is_mapped ? ops_->is_mapped(a, n) : live_is_mapped(a, n);
  };
  const uptr mgr = get_mgr();
  if (!mgr || !is_mapped(mgr, caption_abi::kCapSize)) {
    abort_reload();
    return;
  }
  auto* m = reinterpret_cast<u8*>(mgr);

  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](Waiting&) {
            const bool busy = ops_ && ops_->game_busy ? ops_->game_busy() : live_game_busy();
            if (busy || m[caption_abi::kCapState] != caption_abi::kCapLoaded)
              return;

            const bool on_load =
                ops_ && ops_->on_load_screen ? ops_->on_load_screen() : live_on_load_screen();
            if (on_load) {
              const uptr confirm =
                  ops_ && ops_->find_confirm ? ops_->find_confirm() : live_find_confirm();
              if (confirm != 0)
                return;  // Wait for confirmation dialog to close.
              const uptr list_scr =
                  ops_ && ops_->find_load_list ? ops_->find_load_list() : live_find_load_list();
              if (list_scr != 0 && is_mapped(list_scr + caption_abi::kLoadListList, 8)) {
                uptr list_obj = 0;
                std::memcpy(&list_obj,
                            reinterpret_cast<const u8*>(list_scr + caption_abi::kLoadListList), 8);
                if (list_obj != 0) {
                  if (ops_ && ops_->hide_load_rows)
                    ops_->hide_load_rows(list_obj);
                  else
                    live_hide_load_rows(list_obj);
                  in_place_ = true;
                  hold_input_ = true;
                  state_ = Hiding{0};
                  return;
                }
              }
            }
            (void)start_empty_and_ask(mgr);
          },
          [&](Hiding& h) {
            if (++h.frames < caption_abi::kHideFrames)
              return;
            (void)start_empty_and_ask(mgr);
          },
          [&](Asking&) {
            if (ops_ && ops_->caption_request)
              ops_->caption_request(mgr);
            else
              live_caption_request(mgr);
            if ((m[caption_abi::kCapRequest] & 1u) != 0)
              state_ = Reading{0};
          },
          [&](Reading& r) {
            if (r.frames >= caption_abi::kReloadGiveUpFrames) {
              abort_reload();
              return;
            }
            ++r.frames;
            if (m[caption_abi::kCapState] == caption_abi::kCapLoaded &&
                (m[caption_abi::kCapRequest] & 1u) == 0) {
              if (in_place_) {
                if (ops_ && ops_->refresh_load_list)
                  (void)ops_->refresh_load_list();
                else
                  (void)live_refresh_load_list();
              }
              hold_input_ = false;
              in_place_ = false;
              state_ = Idle{};
              if (ops_ && ops_->on_notice)
                ops_->on_notice("save captions reloaded");
              else
                platform::log_raw("savebackup: captions reloaded");
            }
          },
      },
      state_);
}

// -----------------------------------------------------------------------------
// SaveBackupFeature
// -----------------------------------------------------------------------------

SaveBackupFeature& savebackup_feature() noexcept { return g_savebackup; }

const char* SaveBackupFeature::on_module_init(uptr main_base) noexcept {
  auto res = platform::got_hook<CommitFn>(main_base, "_ZN2nn2fs14CommitSaveDataEPKc",
                                          &hook_commit_save_data);
  if (!res.has_value())
    return res.error();
  g_next_commit = *res;
  return nullptr;
}

void SaveBackupFeature::on_input(platform::InputArbitrator& arb) noexcept {
  if (reloader_.holding_input())
    arb.hold_game = true;
}

bool SaveBackupFeature::mirror_now(platform::IFileSystem& fs, std::string_view src_root,
                                   std::string_view location_label) noexcept {
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir(kBackupsRoot);
  FixedString<32> ts{};
  format_timestamp(ts);
  FixedString<256> dst{};
  auto s = dst.sink();
  s.append(kBackupsRoot);
  s.push_back('/');
  s.append(ts.view());
  if (backup_location && !location_label.empty()) {
    s.append(" - ");
    s.append(location_label);
  }
  const bool ok = copy_tree(fs, src_root, dst.view(), false, false);
  if (ok)
    prune_backups(fs, kSaveBackupsKept);
  return ok;
}

void SaveBackupFeature::prune_backups(platform::IFileSystem& fs, usize keep) noexcept {
  auto dh = fs.open_dir(kBackupsRoot, platform::OpenDirMode::Directories);
  if (!dh.has_value())
    return;
  platform::ScopedDir sd(fs, *dh);

  constexpr usize kMaxDirs = 160;
  std::array<FixedString<96>, kMaxDirs> names{};
  usize count = 0;
  platform::DirEntry e{};
  while (count < kMaxDirs) {
    auto n = fs.read_dir(*dh, {&e, 1});
    if (!n.has_value() || *n == 0)
      break;
    const std::string_view sv = e.name_view();
    if (e.type != platform::DirEntryType::Directory || sv.empty() || sv == "." || sv == "..")
      continue;
    names[count++].assign(sv);
  }
  if (count <= keep)
    return;

  // Simple insertion sort ascending (ISO timestamps sort chronologically).
  for (usize i = 1; i < count; ++i) {
    auto key = names[i];
    usize j = i;
    while (j > 0 && names[j - 1].view() > key.view()) {
      names[j] = names[j - 1];
      --j;
    }
    names[j] = key;
  }

  const usize to_delete = count - keep;
  for (usize i = 0; i < to_delete; ++i) {
    FixedString<256> path{};
    join_path(path, kBackupsRoot, names[i].view());
    (void)fs.delete_tree(path.view());
  }
}

bool SaveBackupFeature::archive_now(platform::IFileSystem& fs, std::string_view custom_name,
                                    std::string_view src_root) noexcept {
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir(kArchivesRoot);
  FixedString<256> base{};
  if (archive_folder.empty()) {
    base.assign(kArchivesRoot);
  } else {
    join_path(base, kArchivesRoot, archive_folder.view());
    (void)fs.create_dir(base.view());
  }

  // Count existing entries to assign #NNN prefix.
  u32 num = 1;
  if (auto dh = fs.open_dir(base.view(), platform::OpenDirMode::Directories); dh.has_value()) {
    platform::ScopedDir sd(fs, *dh);
    platform::DirEntry e{};
    while (true) {
      auto n = fs.read_dir(*dh, {&e, 1});
      if (!n.has_value() || *n == 0)
        break;
      if (e.type == platform::DirEntryType::Directory)
        ++num;
    }
  }

  FixedString<32> ts{};
  format_timestamp(ts);
  FixedString<256> dst{};
  char prefix[16]{};
  std::snprintf(prefix, sizeof(prefix), "#%03u - ", num);
  auto s = dst.sink();
  s.append(base.view());
  s.push_back('/');
  s.append(prefix);
  s.append(!custom_name.empty() ? custom_name : std::string_view("save"));
  s.append(" - ");
  s.append(ts.view());
  return copy_tree(fs, src_root, dst.view(), false, false);
}

bool SaveBackupFeature::restore_from(platform::IFileSystem& fs, std::string_view src_dir,
                                     std::string_view dst_root) noexcept {
  // Pre-restore safety backup.
  (void)mirror_now(fs, dst_root, "pre-restore");
  const u32 changed = compute_changed_caption_slots(fs, src_dir, dst_root);
  internal_commit_ = true;
  const bool ok = copy_tree(fs, src_dir, dst_root, true, true);
  internal_commit_ = false;
  if (ok)
    reloader_.request(true, changed);
  return ok;
}

void SaveBackupFeature::on_frame(bool /*menu_open*/) noexcept {
  reloader_.tick();

  const u32 cur = commit_count();
  if (cur == last_seen_commits_)
    return;
  last_seen_commits_ = cur;
  if (!auto_backup || internal_commit_)
    return;

  bool is_autosave = true;
  if (auto gd = game::active_gamedata(); gd.has_value())
    is_autosave = gd->menu_screen_name() != "Save";
  if (backup_kinds == 1 && is_autosave)
    return;
  if (backup_kinds == 2 && !is_autosave)
    return;

  FixedString<64> loc{};
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      loc.assign(m->view());
  }
  (void)mirror_now(platform::sd_fs(), "save:/", loc.view());
}

void SaveBackupFeature::rebuild_browser() noexcept {
  if (browser_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(browser_page_id_);
  if (!page)
    return;
  page->items.clear();
  app::MenuBuilder sub(ms, browser_page_id_);
  const std::string_view dir = browser_dir_.empty() ? kBackupsRoot : browser_dir_.view();
  sub.heading(dir);

  auto& fs = platform::sd_fs();
  if (auto dh = fs.open_dir(dir, platform::OpenDirMode::Directories); dh.has_value()) {
    platform::ScopedDir sd(fs, *dh);
    platform::DirEntry e{};
    int shown = 0;
    while (shown < 40) {
      auto n = fs.read_dir(*dh, {&e, 1});
      if (!n.has_value() || *n == 0)
        break;
      const std::string_view nm = e.name_view();
      if (e.type != platform::DirEntryType::Directory || nm.empty() || nm == "." || nm == "..")
        continue;
      ++shown;
      // Static storage pool for dynamic entry paths is bounded by kMaxItems.
      static FixedString<256> s_paths[40]{};
      join_path(s_paths[shown - 1], dir, nm);
      const char* p = s_paths[shown - 1].c_str();
      sub.action(s_paths[shown - 1].view(), [p]() noexcept {
        (void)g_savebackup.restore_from(platform::sd_fs(), p);
      });
    }
  }
  sub.back();
}

void SaveBackupFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("save / memfile management", [&](app::MenuBuilder& saves) {
    saves.submenu("save management", [&](app::MenuBuilder& sub) {
      sub.submenu("automatic save archive",
                  [&](app::MenuBuilder& aa) {
                    aa.heading("automatic save archive options")
                        .setting_toggle("enable", auto_backup)
                        .hint("automatically mirror saves to SD on commit")
                        .choice("back up option", backup_kinds, kBackupKindLabels)
                        .indent(2)
                        .hint("which saves are backed up automatically")
                        .setting_toggle("hard saves numbered", hard_numbered)
                        .indent(2)
                        .hint("keep numbered copies of hard saves")
                        .setting_toggle("location in folder name", backup_location)
                        .indent(2)
                        .hint("include the map name in backup folder names")
                        .end_group();
                  })
          .heading("save archives")
          .submenu("manage archives",
                   [&](app::MenuBuilder& mg) {
                     mg.submenu("named archives",
                                [&](app::MenuBuilder& br) {
                                  browser_page_id_ = br.page_id();
                                  br.on_enter([]() noexcept {
                                    g_savebackup.browser_dir_.assign(kArchivesRoot);
                                    g_savebackup.rebuild_browser();
                                  });
                                })
                         .gfx_icon(render::gfx_icon::kFolder)
                         .submenu("automatic archives",
                                  [&](app::MenuBuilder& br) {
                                    br.on_enter([pid = br.page_id()]() noexcept {
                                      g_savebackup.browser_page_id_ = pid;
                                      g_savebackup.browser_dir_.assign(kBackupsRoot);
                                      g_savebackup.rebuild_browser();
                                    });
                                  })
                         .gfx_icon(render::gfx_icon::kFolder);
                   })
          .action("archive now",
                  []() noexcept {
                    app::ui::open_text_input(
                        "archive name", "", 32, app::core_settings().system_keyboard,
                        []() noexcept {
                          (void)g_savebackup.archive_now(platform::sd_fs(),
                                                         app::ui::osk().text());
                        });
                  })
          .hint("save a named archive of the current save file")
          .end_group();
    });
  });
}

void SaveBackupFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("auto_backup_saves", auto_backup);
  v.visit("save_backup_location", backup_location);
  v.visit("save_backup_kinds", backup_kinds);
  v.visit("save_backup_hard_numbered", hard_numbered);
  v.visit_string("archive_folder", archive_folder);
}

bool SaveBackupFeature::on_remote(std::string_view cmd, std::string_view args,
                                  StringSink& out) noexcept {
  if (!iequals(cmd, "savebackup"))
    return false;
  if (iequals(args, "mirror")) {
    const bool ok = mirror_now(platform::sd_fs(), "save:/", "remote");
    out.append(ok ? "savebackup mirror ok\n" : "savebackup mirror failed\n");
    return true;
  }
  if (iequals(args, "archive")) {
    const bool ok = archive_now(platform::sd_fs(), "remote", "save:/");
    out.append(ok ? "savebackup archive ok\n" : "savebackup archive failed\n");
    return true;
  }
  out.append("err: savebackup <mirror|archive>\n");
  return true;
}

}  // namespace gz::features
