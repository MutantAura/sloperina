# sloperinaGZ (`cpp_eh`) — C++23 Review, Bugfix & Maintainability Plan

Actionable backlog from the full-codebase C++23 and `docs/ARCHITECTURE.md` audit at `8bf5c6f` (~36.9k non-generated LOC across 192 files, 14 host unit test suites). Ordered from urgent build/runtime regressions to high-ROI LOC reduction and maintainability cleanups.

**Estimated net impact:** ~3,600–4,300 LOC reduction (~10–12%), ~75 KiB moved from `.data` to `.bss`, ~50+ KiB peak stack reduction, zero layer violations, and fixes for 11 concrete bugs.

---

## Phase 0 — Urgent Build & Runtime Regressions (from `8bf5c6f`)

`src/render/gpu/*.cpp` is not compiled by `make test` (`HOST_LIB_SRCS`), which let three regressions slip into `HEAD`:

- [x] **Fix missing includes in `src/render/gpu/gpu_hud.cpp`:** Uses `app::btn::*` on 40+ lines (`:400-831`) without `#include "app/binds.hpp"` and calls `std::snprintf` 6 times (`:515-851`) without `<cstdio>`. Replace the 6 `snprintf` stick formatters with `StringSink::append_int` (`core/string.hpp`) and resolve the `app::btn::*` dependency cleanly in Phase 3.
- [x] **Fix `push_text_scaled` signature mismatch & overload ambiguity:** `src/render/gpu/gpu_context.hpp:140-141` declares 8 params `(..., f32 sx, f32 sy = 1.0f)` while `src/render/gpu/gpu_context.cpp:721-722` defines 7 params `(..., f32 scale_about_start = 1.0f)`, making `gpu_context.cpp:759` ambiguous and `gpu_menu.cpp:602` link to an undefined symbol.
- [x] **Fix missing `!ov.tris.empty()` check in `src/render/gpu/gpu_context.cpp:1025`:** Triangle-only 3D overlays (e.g., voidmap with UI hidden) currently early-return without drawing.
- [x] **Remove split leftovers:** Nested anonymous `namespace` (`gpu_hud.cpp:105..423`), unused `struct RectF` (`gpu_hud.cpp:14-17`), orphaned comments (`gpu_context.cpp:640`, `gpu_shapes.cpp:325`).
- [x] **Add host syntax-check for `src/render/gpu/*.cpp` in `Makefile`:** Compile with `$(HOSTCXX) $(HOST_CXXFLAGS) -fsyntax-only` as part of `make test` so Switch-only render units cannot break silently.

---

## Phase 1 — Correctness & Integration Bugs (Layers 4–5)

- [x] **Fix frame-advance pause-loop menu deadlock & stale `TripleBuffer` publish (`src/app/runtime.cpp:280-338`):**
  - Extract `sync_bind_enables()` and call it inside `while (fa_paused)` so opening the menu while paused enables `CommandGroup::Menu` binds.
  - Populate or carry forward the full `CpuUiFrame` snapshot before publishing at `:333-337` so recycled triple-buffer slots don't flash stale watches/notices/opacity.
- [x] **Fix freecam menu toggle no-op (`src/features/debug/freecam.cpp:157`):** `MenuSystem` flips `enabled` *before* calling `on_change`, so `set_enabled(enabled)` hits `if (enabled == on) return;` (`:45`) and never attaches/detaches `camera_steer()`.
- [x] **Fix broken bind hint placeholders:**
  - `src/app/runtime.cpp:213`: change `{bind_fa}` / `{bind_fa_run}` → `{bind_advance}` / `{bind_run}`.
  - `src/app/ui/builder.hpp:213`: remove hardcoded `.hint = "L: rebind   L held: unbind"` on `bind_item()` so `default_hint_for()` (`menu.cpp:24-38`) runs and reflects rebound `MenuSelect` / `(required)`.
  - `src/app/binds.cpp:260,263`: replace hardcoded `"L"` / `"B"` with `"{bind_select}"` / `"{bind_back}"`.
- [x] **Fix or scope `src/app/lang.cpp` (`:114-182`) vs `lang/template.json`:**
  - `lang_table().load_from_fs(...)` is never called in `runtime.cpp` (neither on init nor on language change at `:178-179`).
  - Real `lang/template.json` is 67.3 KiB and nested (`{"language": "...", "strings": { ... }}`), whereas `lang.cpp` uses an 8 KiB stack buffer, aborts on nested `{`, caps at `128 × 48` bytes, and corrupts 3-byte UTF-8 / `\t`/`\r` in `unescape_json_str()`.
  - *`tools/lang_template.py` now scans the C++ tree (1341 strings, against 1876 in the checked-in template). `lang/template.json` has not been regenerated; that needs a decision.*
- [x] **Fix `src/app/remote.cpp` mid-script `wait` yielding (`:205-250`) & protocol gaps:**
  - Multi-line scripts with `wait N` currently execute all lines on one frame; persist remaining script lines across frames.
  - Implement documented `repeat` / `input` verbs (feeding `InputArbitrator::remote_*`), append rather than overwrite `out.txt` in `tool_mode` (`:260`), and add `tool_mode` coverage in `tests/test_remote.cpp`.
- [x] **Fix `savebackup.cpp` bugs:**
  - `:684,694`: entering "automatic archives" overwrites `browser_page_id_` and breaks subsequent visits to "named archives".
  - `:564`: skip `"."` and `".."` when counting archives (matching `:144,517,645`).
  - `:649`: display folder name `nm` instead of full path as menu label.
- [x] **Mark `core_settings().dirty = true` from persisted feature widgets (12 files):** Add `MenuBuilder::setting_choice()` and switch persisted `.toggle()`/`.choice()` calls in `airwall`, `voidmap`, `hitview`, `interactview`, `guardview`, `enemyhp`, `markers`, `watches`, `flaglog`, `memfile_browser`, `savebackup`, `lank`.
- [x] **Resolve conflicting/unsynced feature settings:**
  - Unify `freecam.cpp:163` (`"watches_in_free_camera"`) vs `watches.cpp:645` (`"watches_in_freecam"`).
  - Sync `lank.cpp:272-275` (`chosen_` on settings load), `age.cpp:326` (`age_idx` from `current()`), and `levitate.cpp:970-978` (`sync_indices()` on page enter).
  - Auto-hide `"force hookshot storage"` in `hsstore.cpp:161-172` when `env.build->hs_hit_vt` is `nullopt`.
- [x] **Wire or remove unwired hooks/settings:** `Feature::wants_world_freeze()` (`feature.hpp:39`), `CoreSettings::{frame_advance_in_pause, fa_buffer_input, watches_while_exploring, input_display_while_exploring}`, `scene_depth`'s `g_keep_last` (`scene_depth.cpp`), `voidmap`'s `show_areas`/`show_bounds`, and `enemyhp.cpp:108-109` ARGB vs RGBA color byte order.
- [x] **Fix edge cases in Layer 4:**
  - `MenuSystem::create_page()` (`menu.cpp:98-106`): return `std::optional<u16>` instead of `0` (root page!) on overflow.
  - `JobQueue::tick()` (`job_queue.cpp:62-76`): guard against a running job re-submitting its own `JobKey`.
  - `save_pos.cpp:66-73`: resolve anonymous `event_running()` shadowing `gz::game::event_running()`.

---

## Phase 2 — Freestanding C++23 Safety, `.data` Bloat & Stack Budget

- [x] **Move ~75 KiB of polymorphic `Feature` buffers from `.data` to `.bss`:**
  - `src/features/saves/memfile.hpp:472-485`: move `slots_[5]`, `staging_slot_`, and `file_names_[128]` (~70 KiB) into a separate plain all-zero `constinit` `.bss` struct (matching `trail.cpp:15-16`).
  - Move large arrays out of `markers.hpp:56` (~3.5 KiB), `watches.hpp:164,186` (~2.1 KiB), and `flaglog.hpp:30` (1 KiB).
- [x] **Eliminate 8–23 KiB stack allocations on the game thread:**
  - `memfile_browser.cpp:71-76` (~22.7 KiB `dirs`/`files`/`batch`), `savebackup.cpp:509` (~16.6 KiB `names[160]`), `settings.cpp:163-174` (~11 KiB), `memfile.cpp:1183` (~10.7 KiB `MemfileSlot loaded{}` — reuse `staging_slot_`), `savebackup.cpp:101-102` (8 KiB inside recursive `copy_tree`), `markers.cpp:126,154` (8 KiB), `remote.cpp:181-251` (4.6 KiB), and 6× `FixedVec<ActorInfo, 128>` (~10–14 KiB each across `views/` + `physdump.cpp` — replace with a cached per-frame snapshot or callback `game::for_each_actor(fn)`).
- [x] **Enforce freestanding compile-time guards:**
  - Add `constinit` to `src/game/events.cpp:23-27` (the only 5 globals in `src/game/` missing it) and move function-local static arrays in `savebackup.cpp:649`, `markers.cpp:353`, `actors_menu.cpp:89`, `memfile_browser.cpp:237-307` to explicit `constinit` `.bss` globals.
  - Add `static_assert(std::is_trivially_copyable_v<MenuItemPayload> && std::is_trivially_destructible_v<MenuItemPayload>);` in `src/app/ui/menu.hpp:180` (and on all `std::variant` state machines) to prevent `-fno-exceptions` `valueless_by_exception` → `abort()`.
  - Add `consteval` `static_assert` in `src/app/binds.hpp:201-262` verifying `kCommandMeta[i].id == static_cast<Command>(i)`.
  - Fix strict-aliasing lifetime UB in `SmallFn` (`src/app/ui/menu.hpp:44-50`) using placement-new + `std::launder`.
  - Replace raw `std::aligned_alloc` in `src/render/scene_depth.cpp:190` with `GameBuf::alloc`.
  - Replace raw `__atomic_*` builtins in `src/game/game_patch.cpp:123-177` and `src/platform/fs.cpp:70-77` with `std::atomic` / `std::atomic_flag`.
  - Centralize `sinf`/`cosf`/`tanf`/`atan2f` declarations in `src/platform/libc_imports.hpp` (remove scattered `extern "C"` decls in `actors.cpp`, `camera.cpp`, `save_pos.cpp`, `overlay3d.cpp`).

---

## Phase 3 — Architectural Boundaries & Dead Code Pruning (~650–800 LOC)

### Boundary Fixes
- [x] **Eliminate `L3 -> L4` dependency (`render/gpu/` → `app/binds.hpp`):** Move Switch hardware button constants (`btn::*`, `btn_idx::*`), `pack_bind`/`bind_button`/`bind_length`, and `button_name()` down to `src/platform/input.hpp` (re-exporting aliases in `gz::app` if desired). Fixes both `gpu_shapes.cpp:6` and `gpu_hud.cpp`.
- [x] **Eliminate `L5 -> platform/got.hpp` (`savebackup.cpp:19,467-474`):** Move `nn::fs::CommitSaveData` hooking behind `platform/fs.hpp` (or Layer 2).
- [x] **Decide `render/native_ui.{hpp,cpp}` fate & clean `ui_theme.hpp`:** Either relocate `native_ui` to `src/host/` (**-294 LOC** out of Layer 3) and remove `using namespace gz::render::theme;` from `gpu_context.hpp:17`, or unify shared layout/theme code with `src/render/gpu/`.
- [ ] **Make `game_patch.cpp` host-testable:** Route `svc::query_memory` / `svc::get_info` (`game_patch.cpp:241,259,303`) through `IMemory` / platform abstraction. *Open: not done this pass.*

### Zero-Risk Dead Code Removal
- [x] **`src/game/zstd.{hpp,cpp}` (~155 LOC):** Delete unused `ZstdStream`, `zstd_content_size`, `zstd_frame_dict_id`; add `ScopeExit` cleanup guard in `zstd_decompress()` (and cache `ZstdDict` in `romfs.cpp:101-125`).
- [x] **`src/render/` (~275 LOC):** Delete unused `GameFont`/`GlyphMetrics` (`game_font.hpp:76-101`), `BnshShaderInfo`/`parse_bnsh_header` (`ui_shader.cpp:209-237`), `IUiCanvas::{draw_line, draw_rect_turned, draw_icon}` (`native_ui.cpp:20-44`), `game_font_em_for_height`/`game_font_measure`, `scene_depth_lines*`, `GpuOccluder`/`ov.occluders`, `game_image_{ready,lost}`, 4 unused NVN procs & `nvn_freeze*` (`nvn_hook.cpp`), and `clean_target_matches` if held-frame is gone.
- [x] **`src/app/` (~120 LOC):** Delete dead `JobQueue::push()`/`StepFn`, dead `Feature::on_hud()` (`feature.hpp:43`, `runtime.cpp:393,397`), 0-caller legacy `MenuBuilder` `(fn, ctx)` overloads (`builder.hpp:143,181,186,298`), dead `ActionData::{on_change, format_value, ctx}` & `MenuPage::scroll_text`, and unused `Button`/`Buttons` in `binds.hpp`.
- [x] **`src/game/build_info.hpp` & `builds.hpp` (~110–150 LOC):** Prune 34 unreferenced `BuildOffsets` fields, merge 2 exact duplicates (`actor_delete` == `actor_request_delete`, `voxel_mgr_ptr` == `phive_mgr_ptr`), and factor 21 build-invariant struct offsets into a shared `offsets.hpp`.
- [x] **Misc (~55 LOC):** Delete dead `enum class GotError` (`platform/got.hpp:10-15`), unreachable `rebuild_edit_page()` (`markers.cpp:240-288`), redundant `starts_with()` (`memfile_actors.cpp:132`), unimplemented `rebuild_slot_page()` decl (`memfile.hpp:470`), ~15 unused `#include`s across `game/` and `features/`, 7 redundant `!env.build->req_off` null checks, and stale `src/ootgz/` comments in `tools/gendata.py` & `tools/actornames.py`. *Done except the unused-`#include` sweep (no reliable tool for it here).*

---

## Phase 4 — C++23 Modernization & Deduplication (~3,000–3,500 LOC)

### Cross-Cutting C++23 Idioms
- [x] **Compile-time `NamedHash` (`consteval` `murmur3`):** Replace 28 hardcoded hashes in `safety_mgr.cpp:24-53`, 21 *runtime* `murmur3()` calls in `gamedata.cpp:272-288`, 3 magic hashes in `pause_mgr.hpp:12-14`, and ~30 magic hashes across `cheats.cpp`, `memfile.cpp`, `title.cpp`, `age.cpp`, `watches.cpp`.
- [x] **Adopt `<bit>` & `[[nodiscard]]` & `std::to_underlying`:** Use `std::rotl` (`core/hash.hpp:14`), `std::byteswap` (`game_font.cpp:98-116`), `std::bit_cast` (`cpu_ui.cpp:22`, `scene_depth.cpp:309`, `gpu_context.cpp:959`, `astc.cpp:517`, `levitate.cpp:88`), `[[nodiscard]]` on `Result`/alloc/query APIs, and `std::to_underlying` across `binds`, `pouch`, `ui_shader`, `game_font`, `game_image`, `features/`.

### Layer 0–1 (`core/`, `platform/`) — Est. ~160–200 LOC saved
- [x] **`core/string.hpp`:** Delegate `FixedString::append` to `sink().append()`, unify padded int/hex formatting, and add shared `parse_f64`/`parse_f32` + `next_token()` (replacing duplicates in `markers.cpp`, `position.cpp`, and 6 `on_remote` handlers).
- [x] **`core/binary.hpp`:** Simplify `read_be` with C++23 `read_le<T>().transform(...)`.
- [x] **`platform/fs.{hpp,cpp}`:** Deduplicate `ScopedFile`/`ScopedDir` move boilerplate (use `std::exchange`), use `cstr_view()` in `DirEntry::name_view()`, wrap `SdFs::lock()/unlock()` in RAII (`ScopeExit`), and extract the 6× duplicated path-routing prologue in `fs.cpp`.
- [x] **`platform/got.cpp` & `input.{hpp,cpp}`:** Extract `parse_dynamic()` shared by `got_slot()` and `got_export()`; deduplicate `force_active`/`remote_active` in `filter_npad_states()`; use typed `got_hook<Fn>()` in `NpadInput::hook_game()`.

### Layer 2 (`game/`) — Est. ~450–500 LOC saved
- [x] **`game/env.hpp`:** Add `GameEnv::call<Sig>(offset, args...)` (validating `main_base != 0 && offset != 0`), `has_vtable(obj, vt_off)`, and bulk `read_cstr<N>(addr)` (replaces 7 duplicated C-string readers—5 of them slow byte-by-byte—and 30+ `call_game` calls).
- [x] **`game/gamedata.cpp` (~95 LOC):** Templatize `read_value<T>` and `write_shadowed<T>` across `Int`/`Bool`/`Float`/`Enum`/`Vec3`, and deduplicate `get_str`/`str_index`.
- [x] **`game/phive.cpp` (~75 LOC):** Deduplicate 5-hop CCT resolution (`resolve_cct_basic` + `resolve_cct_for`), replace 12 `memcpy`s in `phive_ground_cast()` with a `static_assert`-verified `RaycastHitBuf` struct, and replace `(g_saved, g_saved_count)` with `FixedVec`.
- [x] **Shared `find_scene_component()` (~45 LOC):** Unify duplicated `SceneMgr` lookup across `safety_mgr.cpp:76-101`, `save_pos.cpp:82-115`, and `memfile.cpp:190-208`.
- [ ] **`game/{actors,camera,game_patch,astc}.cpp` (~135 LOC):** Use `Vec3` operators & bulk `read_bytes` vtable copy in `camera.cpp`; `BinaryWriter` & `FixedVec` in `game_patch.cpp`; `clamp()` & `std::bit_cast` in `astc.cpp`; deduplicate running-actor filters in `actors.cpp`. *Partly done: `astc` uses `std::clamp`; the camera, game_patch and actors items are still open.*

### Layer 3 & 6 (`render/`, `host/`) — Est. ~950–1,100 LOC saved
- [ ] **`src/render/gpu/gpu_context.cpp` (~280–320 LOC):** Unify 3× atlas shelf allocator (`alloc_atlas_slot`), table/macro-drive 155L `GpuNvn` proc loader, add `Quad` factories & `push_rect_outline` (eliminates 5× 4-rect borders), deduplicate `TextureBuilder` setup & fade-ramp math, decompose `gpu_ui_init` (182L) and `gpu_ui_render` (132L). *Open.*
- [x] **`src/render/gpu/gpu_hud.cpp` (~250–300 LOC):** Split 755L Input Display into `gpu_input_display.cpp` (breaking up 379L `draw_input_display_at_gpu`), extract `WatchMetrics`/`InputMetrics`/`extract_cell_row`, precompute `kProLBand` AABB at `constexpr`.
- [x] **`src/render/gpu/gpu_menu.cpp` (~120–150 LOC):** Split 492L `emit_menu_panel_gpu` into `measure_menu`, `step_box_transition`, `draw_breadcrumb`, `draw_row_*`; extract `row_height_for()`.
- [ ] **`src/render/gpu/gpu_shapes.cpp` (~80–100 LOC):** Unify `paint_chevron_r`/`l`, share `rounded_box_sdf` with `gpu_hud.cpp`, share `write_rg8_pixel` across all 9 atlas painters. *Open.*
- [ ] **`src/render/scene_depth.cpp` (~110 LOC):** Reuse `NvnPoolProcs`, `NvnSync`, `NvnRegion` from `nvn_types.hpp` and `ticks_to_ms`/`clamp` from `platform`/`core`. *Partly done: `bit_cast`, `std::clamp`, `GameBuf` result memory and a working `keep_last`; it still does not reuse the `nvn_types` structs.*
- [x] **`src/render/game_image.cpp` (~80 LOC):** Extract `open_pictures_cache` + `read_pic_record` (shared by controllers & heart), replace `read_le`/`clamp01` with `core/binary.hpp`/`core/math.hpp`.
- [ ] **`src/render/gpu/gpu_overlay3d.cpp` & `game_font.cpp` & `nvn_hook.cpp` (~170 LOC):** `push_rect_outline`, `std::sort`, `face_info()` preamble, table-driven `hook_getproc`. *Partly done: `hook_getproc` is table-driven (typed `install_proc<Real, Hook>`), the 4 dead NVN procs are gone, and `game_font` uses `std::byteswap`. The overlay3d items are still open.*
- [x] **`src/host/mkips.cpp` (~45 LOC):** Extract `write_branch()`, unify `stp`/`ldp` & `str`/`ldr` encoders (1-bit delta), wrap `FILE*` in RAII, and check `BinaryWriter` return status in `write_insns`.

### Layer 4 (`app/`) — Est. ~460–520 LOC saved
- [x] **`src/app/ui/builder.hpp` (~145 LOC):** Extract private `push()` / `last_item()` / `last_as<T>()` helpers; add `setting_choice()` and `submenu(title)`.
- [x] **`src/app/ui/menu.{hpp,cpp}` (~125 LOC):** Make `SmallAction<N>` an alias for `SmallFn<void(), N>`, extract `compute_scroll_layout()`, reuse `goto_page()`, add `ToggleData::{has_binding,read,write}`, unify `expand_text`/`expand_hint` into `expand_tr<N>()`.
- [x] **`src/app/binds.{hpp,cpp}` (~75 LOC):** Derive `btn::` from `btn_idx::`, variadic `pack_bind`, scoped `enum class RecordState`, `std::array<CmdState, kCommandCount>`, `finish_record()`.
- [x] **`src/app/ui/osk.cpp` (~70 LOC):** Unify `update()` and `update_binds()` navigation/typing, extract `replace_range()`, use `std::array<std::string_view, N>` for key rows.
- [x] **`src/app/{runtime,remote,settings,lang}.cpp` (~125 LOC):** `for_each_feature()` (8 sites), bind `ChoiceData` directly to `core_settings()` (remove shadow indices), reuse `g_about_heading`/`g_about_date`, `append_tool_prefix()` + `parse_field_hash()` in `remote.cpp`, `SaveVisitor::write_key()` in `settings.cpp`, 64-byte `constexpr` table for `fold_latin1()` in `lang.cpp`.

### Layer 5 (`features/`) — Est. ~1,250–1,550 LOC saved
- [x] **Shared `game::current_map()` (~85 LOC):** Replace 21 copies of the 5-line `gd->get_str(kCurrentMap)` block across 12 feature files.
- [ ] **Move bypassed engine walks into Layer 2 (~280 LOC):** Move `kActorComps = 0x270` / actor tree / blackboard / life walks (`memfile_actors.cpp`, `hsstore`, `ragdoll`, `tpose`, `voidmap`, `watches`), flow inspection/skip (`eventskip.cpp` → `game/events.cpp`), `AutoSaveMgr` slot reads (`memfile.cpp` → `game/save_pos.hpp`), `GameData::set_str16` (`title.cpp`), and `link_js_height_ptr()` (`watches.cpp`). *Partly done: `game::scene_components()` replaces the SceneMgr walks (safety_mgr, save_pos, memfile), and memfile's AutoSaveMgr lookup goes through one `autosave_mgr()`. The actor-tree, blackboard and flow walks are still open.*
- [x] **Default `ops_` to `&kLiveOps` in `levitate.cpp` & `savebackup.cpp` (~110 LOC):** Eliminates 40+ `ops_ && ops_->fn ? ... : ...` ternaries.
- [x] **`app::remote_toggle()` + `next_token()` (~160 LOC):** Deduplicate ~12 `on/off/1/0` toggle parsers and 6 tokenizers across 32 `on_remote` overrides.
- [ ] **`memfile` suite cleanup (~280 LOC):** Replace `SzmReader` (`memfile_szm.cpp:108-141`) with `core/binary.hpp` `BinaryReader`, share `MemfileCucco` ser/de & `ScopeExit` cleanup in `decode_szm`, deduplicate `start_gd_load`/`LoadingGd` & `RestoreCamera` transitions in `memfile.cpp`, convert `HeldRestoreState` to `std::variant`, avoid opening `.szm` twice (`memfile.cpp:1154-1178`). *Partly done: `SzmReader` is backed by `BinaryReader`, the section loop uses `BinaryReader`, and `.szm` is opened once on import. `MemfileCucco` ser/de is deliberately left alone, because the CUCO records (padded, fixed stride) and the HELD cucco (packed, conditional) are different wire layouts. The `start_gd_load`/`RestoreCamera` dedupe and the `HeldRestoreState` variant are still open.*
- [x] **Feature-specific cleanups (~350+ LOC):**
  - Share `airwall_t` Euler inverse & containment between `airwall.cpp` and `levitate.cpp` (~70 LOC).
  - `link_menu.cpp` (809L): table-driven gear/item category filters, `wrap_delta()`, `StringSink` instead of 8 `snprintf`s, lambda callbacks (~130 LOC).
  - `MenuSystem::rebuild_page(id, fn)` + lambda callbacks across dynamic browser pages & legacy `void (*)(void*)` menu callbacks (~180 LOC).
  - `watches.cpp`: extract `start_move_edit(i32& x, i32& y)` (~25 LOC).
  - `markers.cpp`: use `ov.ring()`/`ov.beam()` instead of hand-rolled trig (~25 LOC).
