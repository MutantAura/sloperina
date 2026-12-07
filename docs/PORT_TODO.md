# sloperinaGZ — C++23 Port Refactoring & Parity TODO

This document tracks architectural, modern C++23, and `master`-parity improvements identified from auditing `cpp_eh` against [ARCHITECTURE.md](ARCHITECTURE.md) and the C implementation on `master`.

Every item has a stable ID (`PT-01` .. `PT-19`, with Phase 5 broken into `PT-19A` .. `PT-19J`) referenced in source code via `// TODO(PORT_TODO PT-XX): ...` comments.

---

## Phase 1 — Quick Safety, Runtime & `core/` Polish

- [x] **PT-01 — Remove virtual deleting destructors & delete global `operator new`**
  - **Why:** Interfaces (`IMemory`, `IFileSystem`, `IInput`, `Feature`, `SettingsVisitor`, `IUiCanvas`) are never polymorphically `delete`d (all implementations are `constinit` statics or stack/member objects), yet `public: virtual ~IFoo() = default;` forces deleting-destructor vtable slots and the `operator delete` traps in `src/platform/runtime.cpp` (`ARCHITECTURE.md §1.2, §6.1`). Meanwhile global `operator new` is not deleted.
  - **Action:** Change interface destructors to `protected: ~IFoo() = default;` (C++ Core Guidelines C.35), remove `operator delete` traps from `src/platform/runtime.cpp`, and explicitly delete/forbid global `operator new` / `operator delete`.
  - **Files:** `src/platform/runtime.cpp`, `src/platform/memory.hpp`, `src/platform/fs.hpp`, `src/platform/input.hpp`, `src/app/feature.hpp`, `src/app/settings.hpp`, `src/render/native_ui.hpp`.

- [x] **PT-02 — Replace `std::string_view::substr()` to delete UB `std::__throw_out_of_range_fmt`**
  - **Why:** Defining `std::__throw_out_of_range_fmt` in `namespace std` (`src/platform/runtime.cpp`) is UB per `[namespace.std]` and masks accidental throwing STL calls that `lib/imports.txt` is meant to reject (`ARCHITECTURE.md §1.2`). It is only pulled in because ~25 call sites use `.substr()`.
  - **Action:** Add a non-throwing `sv_slice(std::string_view, usize pos, usize len = npos)` helper in `src/core/string.hpp`, replace prefix checks with `starts_with()` / `remove_prefix()`, migrate all `.substr()` calls, and remove `std::__throw_out_of_range_fmt` from `src/platform/runtime.cpp`.
  - **Files:** `src/platform/runtime.cpp`, `src/core/string.hpp`, `src/core/text_formats.hpp`, `src/app/remote.cpp`, `src/platform/fs.hpp`, `src/game/build_info.hpp`, `src/render/gpu_ui.cpp`, `src/features/*`.

- [x] **PT-03 — Use `FixedVec::pop_back()` in `MenuSystem::go_back()`**
  - **Why:** `MenuSystem::go_back()` allocates a temporary `FixedVec` and copies `N - 1` items just to pop the top entry.
  - **Action:** Replace the copy loop with `stack_.pop_back();`.
  - **Files:** `src/app/ui/menu.cpp`.

- [x] **PT-04 — Tighten `GamePtr<T>::read` / `write` template constraint**
  - **Why:** `template <typename U = T> Result<U, MemError> read()` currently allows `GamePtr<u32>::read<f64>()` to compile by overriding `U`.
  - **Action:** Constrain `U` with `std::same_as<U, T>` (still preventing `const void&` formation on `GamePtr<void>`).
  - **Files:** `src/platform/memory.hpp`.

- [x] **PT-05 — Fix `FixedString::assign` self-aliasing & `parse_i64` whitespace bug**
  - **Why:**
    1. `FixedString::assign(sv)` clears `buf_` before copying, silently truncating if `sv` aliases `buf_` (`ARCHITECTURE.md §6.1`).
    2. `parse_i64` strips `-`/`+` and delegates to `parse_u64`, which calls `trim_ascii()` again—accepting `"-   5"` as `-5`.
  - **Action:** Handle overlap safely in `FixedString::assign` (use `if consteval` loop + `std::memmove` at runtime); factor an untrimmed `parse_u64_core()` called by both `parse_u64` and `parse_i64`.
  - **Files:** `src/core/string.hpp`.

- [x] **PT-06 — Clean up `SettingsVisitor` dead declarations, overloads & O(L×K) load**
  - **Why:** `load_settings_text` and `save_settings_text` are declared in `src/app/settings.hpp` with no definition; `visit_bool`/`visit_i32`/`visit_u32` could be unified overloads; and `load_settings()` traverses every feature for every INI line (O(lines × keys) virtual calls).
  - **Action:** Delete the dead declarations, unify `visit(key, T&)` overloads, and parse INI entries into a small table once before visiting features once.
  - **Files:** `src/app/settings.hpp`, `src/app/settings.cpp`.

- [x] **PT-07 — `core/` container, allocator, endianness & concurrency polish**
  - **Why & Action:**
    1. `FixedPool` (`src/core/alloc.hpp`): start `BlockHeader` lifetime properly with `std::construct_at` / placement `new` instead of raw `reinterpret_cast` (strict aliasing / lifetime UB); consider `alloc_as<T>()`.
    2. `FixedVec` (`src/core/containers.hpp`): add `requires std::is_trivially_destructible_v<T>` (or switch to `alignas(T) std::byte` storage with `std::construct_at`/`std::destroy_at`); add `back()` and `emplace_back()`.
    3. `BitFlags<Enum>` (`src/core/containers.hpp`): currently has **0 uses**; modernize with C++23 `std::to_underlying`, add `|=`, `&=`, `~`, and adopt for `MemPerm`, `btn::*`, and NVN pool/barrier flags.
    4. `BinaryReader`/`BinaryWriter` (`src/core/binary.hpp`): assert `std::endian::native == std::endian::little` (or `if constexpr` swap) and generalize `write_be16`/`write_be32` into `template <std::integral T> write_be(T)` / `read_be<T>()` via `std::byteswap`.
    5. `TripleBuffer<T>` (`src/core/triple_buffer.hpp`): separate `write_idx_`, `shared_`, and `read_idx_` with `alignas(64)` to prevent false sharing between the game thread and NVN render thread on Cortex-A78, and add a `publish_with(fn)` helper.
  - **Files:** `src/core/alloc.hpp`, `src/core/containers.hpp`, `src/core/binary.hpp`, `src/core/triple_buffer.hpp`, `src/platform/memory.hpp`, `src/app/binds.hpp`.

- [x] **PT-08 — Deduplicate integer formatting via `<charconv>` & `StringSink`**
  - **Why:** Hand-rolled integer-to-string loops are duplicated in `menu.cpp` (`format_i32`), `settings.cpp` (`append_i64`/`append_hex32`), and `remote.cpp` (`append_u32`), and `Feature::on_remote` hardcodes `FixedString<512>&`.
  - **Action:** Add `append_int` / `append_hex` to `FixedString` (or a non-owning `StringSink` over `std::span<char>`) backed by freestanding `<charconv>` (`std::to_chars`, zero-heap/zero-locale), delete the 3 duplicated formatters, and pass `StringSink&` to `Feature::on_remote`.
  - **Files:** `src/core/string.hpp`, `src/app/feature.hpp`, `src/app/ui/menu.cpp`, `src/app/settings.cpp`, `src/app/remote.cpp`.

---

## Phase 2 — Layer Boundaries & `GamePtr` / C++23 Monadic Adoption

- [x] **PT-09 — Break `L2 (game/) → L4 (app/)` layer violations via `game::GameEnv`**
  - **Why:** 7 `src/game/*.cpp` files include `"app/runtime.hpp"` and call `platform::safe_mem()` directly, violating `ARCHITECTURE.md §1.3` and forcing `tests/fakes/host_stubs.cpp` to stub out `game/` functions instead of testing them with `FakeMemory`.
  - **Action:** Introduce `game::GameEnv { platform::IMemory& mem; uptr main_base; const BuildOffsets& build; }` in Layer 2, pass or bind it without referencing `app/`, and remove `#include "app/runtime.hpp"` from all `src/game/` files.
  - **Files:** `src/game/actors.cpp`, `src/game/camera.cpp`, `src/game/events.cpp`, `src/game/gamedata.cpp`, `src/game/link.cpp`, `src/game/phive.cpp`, `src/game/pouch.cpp`, `tests/fakes/host_stubs.cpp`.

- [x] **PT-10 — Break `L4 (app/) → L5 (features/)` layer violation in `app/runtime.cpp`**
  - **Why:** `src/app/runtime.cpp` includes `"features/saves/savebackup.hpp"` solely to call `savebackup_feature().hook_game(main_base)` during `ootgz_module_init()`.
  - **Action:** Add `virtual const char* on_module_init(uptr main_base) noexcept { return nullptr; }` to `app::Feature` and iterate `feature_registry()` inside `ootgz_module_init()`.
  - **Files:** `src/app/feature.hpp`, `src/app/runtime.cpp`, `src/features/saves/savebackup.hpp`, `src/features/saves/savebackup.cpp`.

- [x] **PT-11 — Adopt `GamePtr<T>` + C++23 `std::expected::and_then` / `transform`**
  - **Why:** `GamePtr<T>` and `GZ_TRY` currently have **0 uses** across `src/`. Meanwhile `game/` and `features/` repeat manual `read_ptr(...)` + `< 0x1000u` null-page checks, and `link_health()` / `link_magic_meter()` return raw dereferenceable `i32*` pointers.
  - **Action:** Migrate multi-level pointer chains in `game/` to `GamePtr<T>::follow()` + C++23 `.and_then()` / `.transform()`, and return `GamePtr<i32>` from `link_health()` / `link_magic_meter()`.
  - **Files:** `src/platform/memory.hpp`, `src/core/types.hpp`, `src/game/link.hpp`, `src/game/link.cpp`, `src/game/actors.cpp`, `src/game/gamedata.cpp`, `src/game/phive.cpp`, `src/game/camera.cpp`, `src/game/pouch.cpp`.

---

## Phase 3 — Compile-Time Type Safety & Declarative Ergonomics

- [x] **PT-12 — SBO lambda `SmallAction` in `MenuBuilder` + `std::variant` `MenuItem`**
  - **Why:**
    1. `MenuBuilder` takes C-style `void (*)(void*) noexcept, void* ctx`, forcing 13 copy-pasted `mark_dirty(void*)` helpers, `const_cast<inv_item_t*>` in `link_menu.cpp`, and `void*` index bit-packing in `warp.cpp`.
    2. `MenuItem` is a fat struct holding fields for all 5 item kinds (~1.5 MiB static `.bss` across `256 × 64` items).
  - **Action:** Add a zero-heap trivially-copyable `SmallAction<16>` callable + `MenuBuilder::setting_toggle()`, and replace `MenuItem`'s mutually-exclusive fields with `std::variant<Label, Submenu, Toggle, IntRange, Choice, Action>` dispatched via `std::visit(Overloaded{...})`.
  - **Files:** `src/app/ui/builder.hpp`, `src/app/ui/menu.hpp`, `src/app/ui/menu.cpp`, `src/features/scene/warp.cpp`, `src/features/link/link_menu.cpp`, `src/features/saves/memfile.cpp`.

- [x] **PT-13 — Replace manual `validate_build()` string list with `ReqOff` / `OptOff` types**
  - **Why:** `validate_build()` in `src/game/build_info.hpp` manually lists ~150 field names as strings; adding a field to `BuildOffsets` without updating `validate_build()`, or misspelling an `.absent` name, goes undetected.
  - **Action:** Introduce a non-default-constructible `ReqOff` (with a `consteval` non-zero check) and `using OptOff = std::optional<u32>` so the compiler enforces completeness automatically and deletes the 110-line validator.
  - **Files:** `src/game/build_info.hpp`, `src/game/builds.hpp`.

- [x] **PT-14 — Strongly typed `GdField<T>` + generic `GameData::get` / `set`**
  - **Why:** `GameData` duplicates 5 `get_*`/`set_*` method families and takes raw `u32` hashes, allowing type/hash mismatches (e.g. `get_int` on a bool field).
  - **Action:** Introduce `template <typename T> struct GdField { u32 hash; ... }` with `GdTraits<T>` and replace parallel accessors with `gd.get(field)` / `gd.set(field, val)`.
  - **Files:** `src/game/gamedata.hpp`, `src/game/gamedata.cpp`.

- [x] **PT-15 — Add checked `call_game<Ret(Args...)>` & typed `got_hook<Fn>()`**
  - **Why:** ~20 call sites repeat ad-hoc `using FooFn = ...; reinterpret_cast<FooFn>(main_base + off)(...)`, and `got_hook` takes untyped `void*` / `void**` returning `const char*`.
  - **Action:** Add a `call_game<Sig>(main_base, offset, args...)` template in `src/game/` and template `platform::got_hook<Fn>()` returning `Result<Fn, GotError>` so replacement/fallback/trampoline signatures are compile-time verified.
  - **Files:** `src/platform/got.hpp`, `src/platform/got.cpp`, `src/game/pouch.cpp`, `src/game/events.cpp`, `src/game/phive.cpp`, `src/features/saves/memfile.cpp`, `src/features/saves/savebackup.cpp`.

- [x] **PT-16 — Migrate generated data tables to `constexpr` C++ & template `WatchType` dispatch**
  - **Why:** `src/game/generated/*.c/.h` still expose C `extern const T arr[]; extern const int n_arr;` pairs requiring raw index loops and `const_cast`; `watches.cpp` duplicates 9-case `switch (w.type)` blocks for locking and formatting.
  - **Action:** Update `tools/gendata.py` and `tools/actornames.py` to emit `inline constexpr std::array` / `std::span` headers (`ARCHITECTURE.md §2, §4.2`), and add a `dispatch_watch(WatchType, auto&& fn)` helper in `watches.cpp`.
  - **Files:** `src/game/generated/data.h`, `tools/gendata.py`, `tools/actornames.py`, `src/features/views/watches.cpp`.

---

## Phase 4 — RAII Resource Ownership & Render Layer Typing

- [x] **PT-17 — RAII `GameBuf` & `ScopedHandle` / `ScopeExit` guards**
  - **Why:** `romfs_read`, `romfs_read_zs`, `zstd_decompress`, `ui_shader.cpp`, `game_font.cpp`, and `memfile.cpp` manage raw owning `u8*` pointers via manual `free()` / `pool_.free()`, `fs.cpp` repeats `CloseFile`/`sd_ipc_close` across 9 error paths, and `events.cpp` manually runs sub-object destructors.
  - **Action:** Add move-only `GameBuf` (over `aligned_alloc`/`free`) and `template <typename H, auto CloseFn> class ScopedHandle` (plus `ScopeExit`) in `src/core/alloc.hpp` and adopt across all owning sites (`ARCHITECTURE.md §3.1, §3.2`).
  - **Files:** `src/core/alloc.hpp`, `src/platform/fs.cpp`, `src/game/romfs.hpp`, `src/game/romfs.cpp`, `src/game/zstd.hpp`, `src/game/zstd.cpp`, `src/game/events.cpp`, `src/features/saves/memfile.cpp`, `src/render/ui_shader.cpp`, `src/render/game_font.cpp`, `src/render/gpu_ui.cpp`, `src/render/nvn_hook.cpp`.

- [x] **PT-18 — Type-safe `NvnStorage<Tag, Size, Align>`, shared `NvnApi`, and `IUiCanvas` resolution**
  - **Why:**
    1. Untyped `NvnObj` (`u8[0x400]`) and `void*` NVN proc parameters enabled the `NVNvertexAttribState` size bug (`ARCHITECTURE.md §6.2`).
    2. `NvnFns` (`nvn_hook.cpp`) and `GpuNvn` (`gpu_ui.cpp`) duplicate NVN proc loading.
    3. `IUiCanvas` (`native_ui.hpp`) is only used by the 65-line toy `CpuCanvas`; `GpuUi` doesn't implement it.
  - **Action:** Define tagged `NvnStorage<Tag, Size, Align>` aliases (e.g. `NvnVertexAttribState` = 4B, `NvnVertexStreamState` = 8B), consolidate proc loading into one shared `NvnApi` struct, and either make `GpuUi` implement `IUiCanvas` (extending it for feathered bands/lines so `host/nativepreview` shares layout code) or remove the unused `IUiCanvas` abstraction.
  - **Files:** `src/render/nvn_types.hpp`, `src/render/nvn_hook.cpp`, `src/render/gpu_ui.cpp`, `src/render/native_ui.hpp`, `src/render/native_ui.cpp`.

---

## Phase 5 — Full Feature Parity & Architecture Completion Against `master` (`PT-19`)

Auditing `cpp_eh` (~14.6k non-generated LOC) against `master` (~58.4k non-generated LOC) and [ARCHITECTURE.md](ARCHITECTURE.md) shows that while Phases 1–4 established the core C++23 idioms (`GameEnv`, `GamePtr`, `ReqOff`/`OptOff`, `SmallAction`, `GameBuf`, `NvnStorage`), large portions of Layers 1–5 are still stubs, thin placeholders, or monoliths (`world_views.cpp`, `debug_tools.cpp`) rather than the modular bolt-on architecture specified in `ARCHITECTURE.md §2, §4.5`.

### How to Execute Phase 5 Without Triggering a Significant Refactor

Naive feature-by-feature porting would force repeated rewrites across 15–30 files because Layer 5 features depend on **four load-bearing contracts** that do not yet exist in Layers 1–4:

1. **Strict bottom-up layer order (`PT-19A` -> `PT-19B` -> `PT-19C` -> `PT-19D` -> `PT-19E..I` -> `PT-19J`):**
   - Land streaming/directory `IFileSystem`, `nn::time`, and layered `InputArbitrator` (**L1**) *before* `savebackup`, `memfile`, `flaglog`, `freecam`, `placer`, and `remote`.
   - Land the 4 missing engine facades (`pause_mgr`, `save_pos`, `nav_state`, `game_patch`) and expand `actors`/`phive`/`pouch`/`astc`/`zstd` (**L2**) *before* any feature that reads Havok worlds, raycasts, spawns actors, or patches RomFS.
   - Land `scene_depth`, `game_image`, filled/depth-tested `Overlay3D`, and `IUiCanvas`-backed `native_ui` (**L3**) *before* dissolving `world_views.cpp` or building rich icon/bar menus.
   - Land dynamic `MenuSystem` (`ChoiceData`, `NumberData`, live `DynamicValue`, `MultiPartRowData`, `on_enter` rebuild), wired `Osk`/`Swkbd`, keyed `JobQueue`, `Lang`, INI key compatibility, and `Feature` lifecycle hooks (**L4**) *before* porting complex interactive UIs (`memfile`, `savebackup`, `watches`, `memview`, `actors_menu`, `link_menu`).
2. **Eliminate L5-to-L5 coupling by sinking shared primitives into Layer 2:**
   - Put terrain/LOS raycasting (`phive::ground_cast`, shared by `voidmap`, `guardview`, `placer`) in `src/game/phive.{hpp,cpp}`.
   - Put 6DOF camera steering & render-camera vtable hooking (`camera::SteerState`, shared by `freecam`, `placer`) in `src/game/camera.{hpp,cpp}`.
   - Put actor query/spawn/kill helpers (`actors_named`/`near`/`find_instance`/`spawn`/`kill`, shared by `memfile`, `actors_menu`, `placer`, `hitview`, `interactview`, `guardview`, `drownview`, `enemyhp`, `cuccotest`) in `src/game/actors.{hpp,cpp}`.
   - Keep `L3 -> L5` clean by passing an optional `NvnTraceHooks` callback table from `frametrace` into `render/nvn_hook` (zero `render/` include of `features/`).
3. **Non-negotiable C++23 & freestanding invariants on every commit:**
   - **Zero `.init_array` & zero hidden heap:** Every new global is `constinit` with explicit `init()`; all dynamic buffers use `GameBuf`, RAII `PoolBuf` (wrapping `FixedPool<4 MiB>`), `ScratchArena`, `FixedVec`, `FixedString`, or `RingBuf`.
   - **Zero raw guest dereferences & zero L5 `safe_mem()` bypasses:** Every memory access in Layers 2 and 5 goes through `game::active_env()` + `GamePtr<T>::follow()` / `.and_then()` / `.transform()` and `call_game<Sig>()`, keeping every feature unit-testable with `FakeMemory`. Remove the lingering direct `platform::safe_mem()` / `app::runtime_state()` calls in `memfile.cpp`, `watches.cpp`, `world_views.cpp`, and `debug_tools.cpp` as each module is ported.
   - **Zero throwing STL / zero UB:** Never call `.value()`, `.at()`, or `.substr()` (use `has_value()` + `*x`, `value_or()`, `sv_slice()`, `StringSink`/`std::to_chars`, `std::byteswap`, `std::to_underlying`, `BitFlags<E>`, `std::variant` + `Overloaded`).
   - **RAII ownership:** Wrap every file/dir handle (`ScopedFile`/`ScopedDir`), `ZstdStream`/`ZstdDict`, `FixedPool` staging slice (`PoolBuf`), and NVN allocation in move-only RAII types.
   - **User-data & binary format parity with `master`:** Adopt `master`'s `"SZMF"` v2 `.szm` TLV+CRC-32 format, `#`-header CSV float `markers.txt`, `settings.ini` key names + `sd:/ootgz/settings.ini` migration, `save-backups/` & `save-archives/` layouts, and `lang/<code>.json`.
   - **Per-sub-phase gate:** Every sub-item (`PT-19A`..`PT-19J`) ships as 1–2 commits passing `make test` (`-Wall -Wextra -Werror`), `./docker-make` (empty `.init_array` + `lib/imports.txt` clean), and Lichii verification where runtime/GPU paths change.

---

### Sub-Phase Breakdown (`PT-19A` .. `PT-19J`)

- [x] **PT-19A — Layer 1 (`platform/`) Foundations: Streaming/Dir `IFileSystem`, `nn::time`, `InputArbitrator`, Ring Log & `swkbd`**
  - **Why first:** `savebackup`, `memfile`, `flaglog`, `frametrace`, `physdump`, `lang`, `freecam`, `placer`, `levitate`, `cuccotest`, `watches`, and `remote` all block on missing Layer 1 capabilities. Building these interfaces once (with matching `FakeFileSystem`/`FakeInput`) avoids rewriting file/input plumbing inside every feature.
  - **How to implement:**
    1. **`src/platform/fs.{hpp,cpp}` & `sd_ipc.{hpp,cpp}`:**
       - Fix mount-prefix routing: mount SD as `"ootgz"` (matching `master` so we never collide with game mounts, while centralizing the root prefix), and route ONLY private SD mount paths to `kaihen_session_` so `save:` and `content:` continue flowing through `nn::fs` SDK calls transparently.
       - Expose `platform::sdk_module()` (`got_module_of(&nn::fs::OpenFile)`) for dynamic SDK symbol resolution (`nn::fs` dir ops, `nn::time`, `nn::swkbd`) without bloating `lib/imports.txt`.
       - Extend `IFileSystem` with:
         - Streaming/offset file handles (`open_file(path, OpenMode) -> Result<FsFileHandle, FsError>`, `file_size`, `read_at(h, off, span)`, `write_at(h, off, span)`, `close_file`) wrapped in a move-only RAII `ScopedFile` (backed by a 64-slot tagged handle table in `SdFs` for kaiHEN + SDK).
         - Directory enumeration (`open_dir`, `read_dir(h, std::span<DirEntry>)`, `close_dir`, `delete_tree`) with `ScopedDir` and `static_assert(sizeof(DirEntry) == 0x310 && offsetof(DirEntry, size) == 0x308)` matching Horizon's `nn::fs::DirectoryEntry` ABI (supporting both `got_export` SDK calls and kaiHEN IPC cmds 9/0/4).
       - Add optional host-injectable IPC transport hooks in `sd_ipc.{hpp,cpp}` (replacing `master`'s `SD_IPC_TEST` macros cleanly) and reconcile the `kSdIpcBad` sentinel (`0xF601u`).
    2. **`src/platform/time.{hpp,cpp}` & `nn_sdk.hpp`:**
       - Declare `nn::time::{PosixTime, CalendarTime, CalendarAdditionalInfo, IsInitialized, StandardUserSystemClock::GetCurrentTime, ToCalendarTime}` (already allowed in `lib/imports.txt`).
       - Provide `platform::now_calendar() -> std::optional<CalendarTime>` (for `savebackup` & `flaglog` timestamps) and `platform::monotonic_ticks()` / `ticks_to_ms()` over `svc::cntpct()` (for `watches` wall-clock timer & 60 Hz lag counter).
    3. **`src/platform/input.{hpp,cpp}`:**
       - Replace the lone `block_game_` / `hide_from_game_` booleans with an explicit layered `InputOverride` / `InputArbitrator` struct inside `NpadInput`:
         - `block_game` (menu open), `hold_game` (frame-advance hold), `freecam_game` (suppresses camera/movement while allowing optional L3 Link control), `hide_from_game` (context-masked bind buttons), `force_state` (buttons + sticks for frame-advance input buffering), and `remote_inject` (buttons + sticks applied *after* `hide_from_game` for `remote` & `cuccotest`), plus `title_buttons` and unknown-button diagnostic logging.
    4. **`src/platform/log.{hpp,cpp}`:**
       - Add the 128-entry in-memory ring buffer (`log_line(idx)`) and spinlocked 32 KiB pending-file buffer stamped with `[sec.ms f<frame>]` + `log_take_pending(std::span<char>)` so `settings_log_frame()` flushes cleanly to `sd:/sloperinaGZ/log.txt`.
    5. **`src/platform/swkbd.{hpp,cpp}`:**
       - Resolve `nn::swkbd` from `platform::sdk_module()` (not `main_base`), fix the `ShowKeyboard` mangled ABI signature (`EPNS0_6StringERKNS0_15ShowKeyboardArgE`), and return typed `Result<void, SwkbdError>`.
    6. **Fakes & Tests:** Update `tests/fakes/{fake_fs.hpp,fake_input.hpp,host_stubs.cpp}`; expand `tests/test_sdfs.cpp` (real `SdFs` routing, dir listing, 64-slot handle table); port `master:tests/sd_ipc.c` to `tests/test_sd_ipc.cpp`.
  - **Files:** `src/platform/{fs,sd_ipc,input,log,swkbd}.{hpp,cpp}`, `src/platform/time.{hpp,cpp}`, `src/platform/nn_sdk.hpp`, `tests/fakes/*`, `tests/test_sdfs.cpp`, `tests/test_sd_ipc.cpp`.

- [x] **PT-19B — Layer 2 (`game/`) Engine Facades, Full ASTC/Zstd Decoders & Generated `std::span` Completion**
  - **Why second:** Every Layer 3 asset loader (`game_image`) and every Layer 5 view/save/debug feature builds directly on these typed facades. Putting shared engine traversal & raycasts in Layer 2 prevents duplicate offset math and circular `features/` dependencies.
  - **How to implement:**
    1. **Create the 4 missing `ARCHITECTURE.md §2` facades** (all strictly via `game::active_env()` + `GamePtr<T>` + `call_game<Sig>()`):
       - `src/game/pause_mgr.{hpp,cpp}`: `PauseMgr` typed wrapper (`pause_id`, `count`, `add`, `freeze`, `set_masks`, `list` using `build->pause_mgr_ptr`).
       - `src/game/save_pos.{hpp,cpp}`: `AutoSaveMgr` slot/line/state reader (`vt_autosave`, `safety_search`) for `flaglog`, `watches`, and `memfile`.
       - `src/game/nav_state.{hpp,cpp}`: `UIMgr` dialog & screen inspector (`dialog_read`, `dialog_open`, `wheel_phase`, `menu_screen` via `ui_screen_name`/`msgdlg_*`/`ui_screen_phase`) for `runtime.cpp` hide-over-wheel logic, `savebackup` autosave detection & caption refresh, and `remote` `talk`/`choose`.
       - `src/game/game_patch.{hpp,cpp}`: Runtime RomFS/SARC file patching service (`nn::fs` GOT wrapping, zstd-stored SARC/BYML patching, incremental memory anchor scan) used by `lank` and testable offline.
    2. **Expand existing Layer 2 facades to full `master` parity:**
       - `src/game/actors.{hpp,cpp}`: Typed `Actor` handle facade + `actors_named`, `actors_near`, `actors_near_point`, `actors_all`, `enemies_read`, `actor_read`, `actor_pack_name`, `actor_instance_id`, `actor_find_instance`, `actor_layout_string`, `actor_kill` (`death_request`), `actor_despawn`, and async `actor_spawn` / `spawn_poll` / `spawn_cancel` (using `actor_create_mgr_ptr`, `actor_handle_*`, `owned_horse_*`).
       - `src/game/phive.{hpp,cpp}`:
         - CCT & motion record: `cct_motion_record` (`hknpMotion` via `phive_mgr_ptr`), `cct_noclip_begin/move/end/active`, `cct_teleport`, `cct_velocity`, `cct_set_vertical_velocity`, `cct_reset_vertical_velocity`, `cct_body_velocity`, `cct_body_add_vertical_velocity`, `cct_on_ground`, `cct_clear_fall_distance`.
         - Havok world & shapes: typed read-only walkers for `hknpWorld` 0 (entities) & 1 (sensors), `hknpBody`, and `hknpConvexShape` (sphere, capsule, polytope vertices/faces/indices) shared by `hitview`, `physdump`, and `trail`.
         - Raycast service: `phive::ground_cast(origin, dir, max_dist)` wrapping `phive_raycast`, `vt_raycast_hit`, `vt_raycast_filter` — shared by `voidmap`, `guardview`, and `placer`.
       - `src/game/pouch.{hpp,cpp}`: Multi-frame `JobQueue`-keyed mutations (`pouch_give_here`, `pouch_gear`, `pouch_ocarina`/`set_ocarina`, `pouch_unequip`, `pouch_equip_shield_now`, `pouch_button`, `pouch_clear_buttons`/`cancel`), `upgrades[]` tier helpers (`upgrade_level`/`set`/`pending_level`), and `ui_find_screen`/`ui_refresh_now`/`hud_refresh_now`/`gear_reapply_now`.
       - `src/game/gamedata.{hpp,cpp}`: Add `GdField<Vec3>` (`get`/`set`), `gd_reset`, `gd_type_at`, `gd_str_index`, `gd_game_paused`/`pausing`/`menu_screen`/`menu_screen_name`, and expose `GD_FIELD_RESET_BITS` (`0x08`) / `GD_FIELD_SAVE_FILE` (`0x10`) in `patch_abi.hpp` or `gamedata.hpp` (for `flaglog` & `memfile`).
       - `src/game/link.{hpp,cpp}`: Add `link_facing`, `link_equip_component`, `link_equip_owner`, and `link_js_height_ptr()`.
       - `src/game/events.{hpp,cpp}`: Add `request_event` / `request_event_from` with starter `Mat34` + actor handle (`event_req_starter_mtx`, `actor_handle_entry`).
       - `src/game/camera.{hpp,cpp}`: Add shared `CameraSteer` 6DOF math helper and safe render-camera vtable clone/hook (`[[main+camera_ptr]+0x68]` slots 4 & 11) used by `freecam` & `placer`.
       - `src/game/safety_mgr.{hpp,cpp}`: Add `SafetyFlag` `BitFlags`, `safety_addresses`, `safety_setting_name`, `safety_flags_text`.
       - `src/game/zstd.{hpp,cpp}`: Add move-only RAII `ZstdDict` (`load`/`free`), `ZstdStream` (`step`), `zstd_content_size`, `zstd_frame_dict_id`.
       - `src/game/astc.{hpp,cpp}`: Replace the void-extent-only stub with the full 4x4 LDR ASTC decoder (partitions, ISE, weights, endpoints) into `std::span<u8>` (needed by `game_image`).
    3. **Complete generated-table C++ `std::span` facades (finish PT-16):**
       - Add missing `gz::game::data::*()` `std::span` accessors in `src/game/generated/{data,actornames,flagnames,memfilefields}.h` for `airwalls`, `airshapes`, `airmaps`, `exits`, `exitmaps`, `places`, `placemaps`, `rails`, `rail_points`, `railmaps`, `rail_owners`, `interact_clients`, `interact_areas`, `actornames`, `flagnames`, and `memfilefields` (or emit pure C++ headers from `tools/gendata.py` & `tools/actornames.py`) so zero Phase 5 code uses raw C `data_n_*` globals.
    4. **Host tests:** Port `master:tests/cct.c` (`tests/test_cct.cpp`) and `master:tests/gamepatch.c` (`tests/test_gamepatch.cpp`); expand `tests/test_safety.cpp` and `tests/test_gamedata.cpp` (testing real Layer 2 `.cpp` against `FakeMemory`).
  - **Files:** `src/game/{pause_mgr,save_pos,nav_state,game_patch}.{hpp,cpp}`, `src/game/{actors,phive,pouch,gamedata,link,events,camera,safety_mgr,zstd,astc}.{hpp,cpp}`, `src/game/generated/*.h`, `tests/test_{cct,gamepatch,safety,gamedata}.cpp`.

- [x] **PT-19C — Layer 3 (`render/` & `host/`) Full GPU Pipeline, `SceneDepth`, `GameImage`, Unified `Overlay3D` & `NativeUi` / `nativepreview`**
  - **Why third:** All 8 world views, `markers`, `placer`, `enemyhp`, `frametrace`, and the full game-styled menu/HUD/input-display depend on these rendering primitives. Replacing `nvn_hook.cpp`'s 3x3 `ClearColor` dot hack and 2-panel `TextPanel` model *before* porting views and rich menus prevents touching every view/menu twice.
  - **How to implement:**
    1. **`src/render/scene_depth.{hpp,cpp}`:** Replace the 13-line stub with real `nvnCommandBufferCopyTextureToTexture` hooking (`FMT_DEPTH32F` detection), async `CopyTextureToBuffer` point probes + fence readback for enemy HP occlusion (`ask_bars`/`bar_alpha`), and compressible `Depth32F` copy for depth-tested GPU world lines/tris.
    2. **`src/render/game_image.{hpp,cpp}`:** Port async RomFS ASTC/BNTX streaming (`GAMEIMAGE_*` cursor/glow/ornaments/controller diagrams/magic gauge + `GAMEPIC_*` ~90 item/bottle/trade icons), SD cache (`sd:/sloperinaGZ/cache`), and 64x64 RGBA icon atlas using `game/romfs`, `game/zstd`, `game/astc`, and `GameBuf`.
    3. **`src/render/game_font.{hpp,cpp}` & `src/render/gpu_ui.{hpp,cpp}`:**
       - Add `gamefont_kern`, `gamefont_measure`, `gamefont_em_for_height`, 1/64px subpixel advances, and `begin_draw`/`draw_complete` retry semantics.
       - Expand `gpu_ui`: quad budgeting (`reserve`/`quads_free`), `scale`/`alpha`/`rect_turned`, procedural coverage shapes, `world` pass (`line_depth`/`line_scene`, translucent `face`/`triangle`, `GpuOccluder` Link-mask planes), BNTX `image`/`image_mapped`, icon atlas drawing, and `atlas_resetting` fence wait.
    4. **`src/render/overlay3d.{hpp,cpp}`:** Expand `Overlay3DList` (triple-buffered, with larger BSS/pool-backed capacity) to support every 3D primitive needed by all 8 views + `markers` + `placer` + `hsstore`:
       - `OverlayLine` (width, depth-test / x-ray flags, proper near-plane 3D clipping).
       - `OverlayTri` / `OverlayQuad` (translucent filled surfaces with depth-test / x-ray flags for `voidmap`, `hitview`, `guardview`, `trail`, `airwall`).
       - `OverlayBar` (projected 1920x1080 enemy HP bar with drain trail, `scene_depth` probe slot, `xray` flag, Clarimo label).
       - `OverlayLabel` & `GpuOccluder` (Link occlusion box).
       - Delete the `ClearColor` 3x3 scissor-dot loop in `nvn_hook.cpp` once `gpu_ui` renders `Overlay3DList` directly (keeping a clean `draw_rects` fallback only if `gpu_ui` is unavailable).
    5. **`src/render/nvn_hook.{hpp,cpp}`:**
       - Add clean-frame freeze/hold (`nvn_freeze`, `nvn_present_held`, `keep_clean_copy`, `clean_baked`, `nvnWindowAcquireTexture`/`nvnQueueWaitSync`) for frame advance & freecam/placer.
       - Add `WORLD_UNDER_HUD` texture/sampler pool & `SetRenderTargets` hooks, `scene_depth` hook delegation, `visible_area`/`origin_lower_left`/`auto_scale`, `nvn_texdump`, and a decoupled `NvnTraceHooks` callback struct (`nvn_set_trace_hooks(...)`) for `frametrace` (zero `L3 -> L5` dependency).
    6. **`src/render/cpu_ui.{hpp,cpp}`, `src/render/native_ui.{hpp,cpp}` & `src/host/nativepreview.cpp`:**
       - Upgrade `cpu_ui.hpp` from 2 `TextPanel`s to the 4-panel structured frame (`MenuFrame`, `WatchFrame`, `LogFrame` fading history, `InputDisplayFrame` + `GuideFrame` + `PauseIcon` + `Splash`, plus `gfx_style`, `gfx_opacity`, placement corners/custom XY, `squeeze_from`, `inner_scroll`).
       - Extend `IUiCanvas` (quads, feathered bands, rotated rects, lines, Clarimo text, BNTX images/icons, vector symbols) and move all game-styled menu/watch/pad/guide/cursor/transition layout logic into `src/render/native_ui.{hpp,cpp}` so both `GpuUiCanvas` (Switch 2) and `CpuCanvas` (`src/host/nativepreview.cpp` + `src/host/gpu_ui_stub.cpp`) share one layout implementation.
    7. **Host tests:** Expand `tests/test_render_format.cpp` to cover `master`'s 25-pair/20-unsupported format cache invalidation and `clean_target_matches` held-frame guards; add `make nativepreview` target and verify host panel rendering.
  - **Files:** `src/render/{scene_depth,game_image,game_font,gpu_ui,overlay3d,nvn_hook,cpu_ui,native_ui}.{hpp,cpp}`, `src/host/{nativepreview,gpu_ui_stub}.cpp`, `tests/test_render_format.cpp`, `Makefile`.

- [x] **PT-19D — Layer 4 (`app/`) Rich Dynamic UI, Wired OSK/`swkbd`, Keyed `JobQueue`, `Lang`, `Settings`/`Binds` Parity & `Remote` Engine**
  - **Why fourth:** `link_menu`, `memfile`, `savebackup`, `watches`, `markers`, `actors_menu`, `memview`, and per-actor view browsers all require dynamic pages, `Choice`/`Number`/multi-part widgets, OSK text input, keyed jobs, and menu-reflected remote commands. Upgrading Layer 4 once means every Layer 5 feature lands cleanly in one pass.
  - **How to implement:**
    1. **Declarative & Dynamic `MenuSystem` / `MenuBuilder` (`src/app/ui/{menu,builder}.{hpp,cpp}`):**
       - Extend `MenuItemPayload` `std::variant` with:
         - `ChoiceData` (option list + optional `GamePic` icons + getter/setter or `i32*`).
         - `NumberData` (int/float/hex with L-held 10× acceleration, L-press fill/default action, and inline edit mode `edit_alone`).
         - `DynamicValueData` (callback writing live formatted text via `StringSink` per frame — replaces stale static strings in `status`, `timeofday`, `warp`, `savebackup`, `memfile`).
         - `MultiPartRowData` (horizontal multi-part rows with per-part hints & repeat for `memview`, `watches`, `actors_menu`).
       - Support `MenuPage::on_enter` / `DynamicPageBuilder` (rebuilds a page's items on entry or dirty flag without reallocating `MenuSystem`), `inner_first`/`inner_rows` nested scrolling, `pinned`/`pinned_end`/`footer`/`scroll_text` modes, `grid`/`squeeze_from` alignment, `GamePic` item icons, `log_label` auto-logging, `{key}` `binds_expand` substitution, and `menu_last` reopen-where-closed memory.
       - Widen `SmallAction<24>` if needed for 2-pointer + index captures while remaining trivially copyable and zero-heap.
    2. **Unified Text Input (`src/app/ui/osk.{hpp,cpp}`):**
       - Upgrade `OskState` with cursor movement (`insert`/`erase` at cursor) and `space`/`back`/`del`/`ok` command row; expose `app::open_text_input(title, initial, max_len, SmallAction<24> on_commit)` which dispatches to `platform::show_swkbd()` when `system_keyboard` is enabled (falling back cleanly to the in-menu OSK modal).
    3. **Keyed `JobQueue` (`src/app/job_queue.{hpp,cpp}`):**
       - Add typed `JobKey` replacement/deduplication (`submit(key, step_fn, state)`), `is_pending(key)`, `cancel(key)`, and built-in `JobState` (`step`, `std::array<u64, 4> args`) so `pouch`, `memfile`, `remake`, and `actors_menu` share one safe deferred scheduler.
    4. **Wire `app/lang` (`src/app/lang.{hpp,cpp}`):**
       - Load `sd:/sloperinaGZ/lang/<code>.json` (15 language codes), add UTF-8 `\uXXXX` + Latin-1 accent folding, and provide `T(key)` + `TF(key, ...)` with format-specifier safety validation on loaded strings.
    5. **`app/binds` & `app/settings` Compatibility (`src/app/{binds,settings}.{hpp,cpp}`):**
       - Reconcile INI key names with `master` (`bind_menu_up/down/left/right`, `bind_savepos/loadpos`, `cheats` bitmask with legacy-alias fallback), add `sd:/ootgz/settings.ini` fallback migration, `settings_version`, and periodic `settings_log_frame()` flushing `platform::log_take_pending()` to `sd:/sloperinaGZ/log.txt`.
       - Add `binds_fire(cmd, hold_frames)`, `cmd_cancelled`, `binds_expand`, immediate save on rebind, and `command_context` (`CMD_RISE`/`SINK`/`HOVER` active only while levitating).
    6. **Decoupled `app::Feature` Hooks & `app/runtime.cpp` Lifecycle:**
       - Add default-empty optional virtual hooks to `app::Feature` (`on_input(platform::InputArbitrator&)`, `wants_world_freeze()`, `on_frame_end()`, `on_pause_tick()`).
       - Upgrade `runtime.cpp`: `frame_advance_in_pause`, `pause_display` icon, `fa_buffer_input`, tap-vs-hold auto-repeat stepping, camera-tool freeze loop (`fa_tools_frame` + `nvn_freeze`/`nvn_present_held`), `hide_in_game_menus` / `hide_over_item_wheel` / `hide_world_over_item_wheel` (via `game/nav_state` + `game/gamedata`), and `remote_take_pause`/`step`/`run`.
    7. **`app/remote.{hpp,cpp}` Core Script Engine:**
       - Add `repeat`/`end`, `wait until`, `onerr`, `pause`/`step`/`run`, `input` (buttons + sticks), `fire`, `do`, menu-reflected `set`/`get`/`list`/`open` (so features don't duplicate menu toggles in `on_remote`), `flag`, `str`, `event`, `echo`, `actor`, `attention`, `findref`, `pausetype`, `rtlist`, `rtbinds`, `hudtest`, `texdump`, and rich `status` player telemetry.
    8. **Host tests:** Expand `tests/test_remote.cpp` (multi-frame scripts, input/stick injection, menu/OSK driving), `tests/test_binds.cpp` (recording, persistence, context masking), and `tests/test_settings.cpp` (migration & full key round-trip).
  - **Files:** `src/app/{feature,runtime,job_queue,binds,settings,lang,remote}.{hpp,cpp}`, `src/app/ui/{menu,builder,osk}.{hpp,cpp}`, `tests/test_{remote,binds,settings}.cpp`.

- [ ] **PT-19E — Layer 5 (`features/link/` & `features/scene/`) Full Feature Parity + Add `remake`**
  - **Why:** Brings all core Link, Inventory, and Scene features to 100% `master` parity on top of the Layer 2 (`phive`, `pouch`, `events`, `game_patch`) and Layer 4 (`MenuBuilder`, `JobQueue`, `Binds`) foundations.
  - **How to implement:**
    1. **Add `src/features/link/remake.{hpp,cpp}`** and register in `src/features/registry.cpp`: two-load Link remake state machine (`std::variant`) restoring clothes and position.
    2. **Complete `levitate.{hpp,cpp}`:** Port full `hknpMotion` record control (`game/phive`), camera-relative stick movement (`levitate_move_speed` setting), `R3` hover, `RISE_RAMP`, wall repulsion (`levitate_through_walls`), fall-distance/damage protection, exit-zone restore, and `CMD_RISE/SINK/HOVER` context masking via `on_input`.
    3. **Complete `link_menu.{hpp,cpp}`:** Add `link > status` (live health/containers/rupees/age/HS/map readouts, `reset jump height`, worn equips viewer), child/adult/universal item grouping, hookshot/swords/big sword/shields/tunics/boots/echo gem/mask-slot/upgrade-tier/bottle `ChoiceData` selectors with `GamePic` icons, ammo/magic/skulltula/small-key `NumberData` steppers, and `equip`/`button` remote verbs.
    4. **Complete `cheats.{hpp,cpp}`:** Implement real `Speed2x` physics/velocity logic, fix `WalkThroughWalls` (restore `false` on disable, stuck-on-wall detection, exit-zone collision check), and reconcile `cheats` settings persistence.
    5. **Complete `age`, `position`, `lock`, `hsstore`, `ragdoll`, `tpose`, `lank`, `title`, `warp`, `timeofday`, `eventskip`, `quests`:**
       - `age`: `wanted_age`, `_Child`/`_Adult`/`HyruleCastle`/`GanonCastle` map swap, `AnotherEraEquip*` swap, `override age` (`DebugParam.IsSetChildhoodManually` hold + undo), `age_reload_map_as`, `age_warp_to_silent`, `CMD_RELOAD_MAP`.
       - `position`: `hknpMotion` record writes, saved facing (`link_facing`), cross-map guard, button-release wait, `lock_hold_set` multi-write settle/retry, `position_set` (`place`), `position_goto`, XYZ `NumberData` steppers.
       - `lock`: map-change auto-unlock, `lock_hold_set`, build availability checks (`pair`/`abyss_check`).
       - `hsstore`: 44-word `hit_words[]` contact-list injection, `Shootable_Hook` boxes/chain/furthest-point tracking (`hsstore_hook_pos`, `hookshot_hook_shown`).
       - `ragdoll`: `ragdoll_controller` (`C+0x17C`) reaction tracking, pre-velocity capture + vertical momentum transfer to ragdoll bones, `H` delta logging.
       - `tpose`: restore original Face bone mask when toggled off.
       - `lank`: wire `lank_swap_names` AnimationParam patching through `game/game_patch` + `age_set_override` + `remake`.
       - `title`: menu `B`-closing, `DefaultParentEvent`/`DefaultBootEvent` carriers, `Sequence_ToTitleFromGameOver`, load/warp waiting, `CMD_TITLE`.
       - `warp`: `warp_request_event`/`from`, `warp_last_target`, live `warp_state` status, `override age` hook.
       - `timeofday`: `tod_get` (`+0x30`), `tod_address`, hour/minute `NumberData` steppers, live clock label, `tod_frozen`.
       - `eventskip`: `eventskip_flow_name`, `eventskip_end_now`, `CMD_END_CUTSCENE`.
       - `quests`: remove 48-quest menu cap, add `"mark tutorials as seen"`.
    6. **Host tests:** Port `master:tests/levitate.c` (`tests/test_levitate.cpp`); expand `tests/test_link_features.cpp`.
  - **Files:** `src/features/link/{remake,levitate,link_menu,cheats,age,position,lock,hsstore,ragdoll,tpose,lank,title}.{hpp,cpp}`, `src/features/scene/{warp,timeofday,eventskip,quests}.{hpp,cpp}`, `src/features/registry.cpp`, `tests/test_levitate.cpp`, `tests/test_link_features.cpp`.

- [ ] **PT-19F — Layer 5 (`features/saves/savebackup`) Full SD Mirror, Named Archives & Live Caption Refresh**
  - **Why:** Currently only hooks `CommitSaveData` and increments a counter (51L vs `master` 1,264L).
  - **How to implement:**
    - Build entirely on `platform::IFileSystem` (streaming copy + dir enumeration + `delete_tree`), `platform::now_calendar()`, `game/nav_state`, and `game/build_info` (`caption_*`, `vt_load_list`, `vt_save_load_confirm`) using `GameBuf` for chunked copy (zero stack blowup, zero leaks).
    - **Automatic SD mirror on commit:** Recursive mirror of `save:` to `sd:/sloperinaGZ/save-backups/<YYYY-MM-DD_HH-MM-SS>[ - <location>]/` (skipping `save_mount` collisions, pruning oldest beyond `SAVE_BACKUPS_KEPT = 100`, detecting autosave vs hard save via `nav_state`).
    - **Named/numbered archives & folder browser:** `sd:/sloperinaGZ/save-archives/[folder/]#NNN - <name|location> - <date>/`, `archive_now`, dynamic `on_enter` folder browser (OSK rename, mkdir, rmdir, delete), and safe `restore` (pre-restore safety backup, `copy_tree` excluding options with per-file `CommitSaveData`).
    - **Live Load-screen caption refresh:** Diff per-slot `caption.sav` -> trigger `caption_empty_entry` partial reload or full `CAP_STATE = 1` reload + `vt_load_list` in-place refresh so restored saves appear immediately without rebooting.
    - **Settings:** `auto_backup_saves`, `save_backup_location`, `save_backup_kinds`, `save_backup_hard_numbered`, `archive_folder`.
    - **Host tests:** Port `master:tests/save_caption_reload.c` (`tests/test_save_caption_reload.cpp`) + `FakeFileSystem` mirror/prune/archive/restore tests.
  - **Files:** `src/features/saves/savebackup.{hpp,cpp}`, `tests/test_save_caption_reload.cpp`.

- [ ] **PT-19G — Layer 5 (`features/saves/memfile*`) Full `SZMF` v2 Format, Actor/Blackboard/Cucco/Held/Camera Restore & SD Browser**
  - **Why:** Currently 438L with an incompatible `"SZM1"` flat format vs `master`'s 5,783L `"SZMF"` v2 TLV snapshot engine.
  - **How to implement (clean 3-file split per `ARCHITECTURE.md §2`):**
    1. **Add RAII `PoolBuf` wrapper** in `src/core/alloc.hpp` (move-only slice allocated from `FixedPool<4 MiB>`) so staging/export/actor-BB buffers never leak across state-machine timeouts or early returns.
    2. **`src/features/saves/memfile_szm.cpp` (`SZMF` v2 binary codec via `core/binary.hpp`):**
       - Implement exact `master`-compatible `SZMF` v2 header (`>=164B`: `magic[4] = "SZMF"`, `format = 2`, `header_size`, `body_size`, `body_crc` CRC-32, `child`, `game[16]`, `sloperina[32]`, `map[GD_STR_LEN]`, `name[32]`) and TLV sections `{u32 tag, u32 size}`: `GDAT`, `SSCL`, `SSTR`, `STAT`, `CAMR`, `ACTR`, `ABBD`, `CUCO`, `HELD`, `XTRA`.
    3. **`src/features/saves/memfile_actors.cpp` (Actor, Blackboard, Cucco & Held-Actor Engine):**
       - Capture/restore scene actors via `game/actors` (match by Banc `PreActor` `InstanceId` + FNV-1a `name_hash`, transforms/rot/HP, dead-enemy deletion via `actor_request_delete`).
       - Capture/restore packed 128 KiB Blackboard primitive pool (`ABBD`).
       - Capture/restore per-Cucco home/drown/fade/water state (`CUCO`, 64B) + deferred `InterruptDrown` jobs via `JobQueue`.
       - Capture/restore held actor (`PlayerLifterComponent`/`LiftableComponent`: find/spawn/bind + actor/AI BB + optional Cucco, `HELD`).
    4. **`src/features/saves/memfile.{hpp,cpp}` (5-Slot Orchestrator & SD Folder Browser):**
       - Expand to 5 slots (`kMemfileSlots = 5`), wire slot hotkeys (`CMD_MEMFILE_SAVE/LOAD/NEXT/PREV`), and implement the full `std::variant` state machine (`Idle`, `SavingGd`, `CancelEvent`, `LoadingGd`, `WaitLoading`, `FastWaitReset`, `RestoreActors`, `RestoreHeld`, `RestoreCamera`, `CameraGuard`).
       - Capture/restore `memfilefields` session scalars & strings (`SSCL`/`SSTR`), MP, Nayru's Love, clock time, facing, CCT velocity, fall/JS state, `AutoSaveMgr` slots, `player_restart`, `sead::GlobalRandom` RNG, Probe C `void_ring_*` (`STAT`/`XTRA`), and full camera state + AI action nodes (`<=16`) + `camera_snap`/`camera_arrive` + 4s `camera_guard` (`CAMR`).
       - Add dynamic `sd:/sloperinaGZ/memfiles/` folder browser (OSK export/import/mkdir/rmdir/delete) and settings (`memfile_fast_reload`, `memfile_session`, `memfile_actors`).
    5. **Host tests:** Expand `tests/test_memfile.cpp` to match `master:tests/memfile.c` coverage (CRC-32, all 10 TLV sections, version guards, async staging, fast vs full reload, actor/BB/Cucco/held/camera/RNG/cutscene cases).
  - **Files:** `src/core/alloc.hpp`, `src/features/saves/{memfile.hpp,memfile.cpp,memfile_szm.cpp,memfile_actors.cpp}`, `tests/test_memfile.cpp`.

- [ ] **PT-19H — Layer 5 (`features/views/`) Full `watches`, `markers` & Dissolving `world_views.cpp` into 8 Bolt-On Features**
  - **Why:** `watches.cpp` (235L vs 1,183L) and `markers.cpp` (incompatible format) are incomplete, and `world_views.cpp` (325L monolith) violates `ARCHITECTURE.md §2, §4.5` while drawing placeholder boxes/rings instead of real Havok/voxel/LOS geometry.
  - **How to implement:**
    1. **`src/features/views/watches.{hpp,cpp}`:**
       - Implement all 29 built-in watches (`W_X..W_RESPAWN_Z`, including `W_AIRWALL`, `W_JS_HEIGHT`, `W_SAFETY`, `W_DOOR_CLOSE`, `W_DROWN*`, `W_RESPAWN*`) with per-watch display formats (`dec`/`hex`/`rad`/`flags`/`m:s`), custom OSK labels (`WATCH_LABEL_MAX = 12`), special value locks (`W_TIME_OF_DAY`, `W_FACING`, `W_Y_SPEED`), reorder/hide/remove dynamic menu, `cntpct` wall-clock timer + 60 Hz lag counter, Input Display (`row`/`Pro`/`minimal`, 3 sizes, attach above/below watches or free move via `InputDisplayFrame`), binds (`CMD_WATCHES/TIMER/RESET_TIMER/RESET_LAG/RESET_JS`), and full settings persistence (`watch_list`, `watch_types`, `watch_labels`, `watches_*`, `input_display_*`).
    2. **`src/features/views/markers.{hpp,cpp}`:**
       - Switch `markers.txt` to `master`-compatible `#`-header CSV float format (`<0|1>, <x.2f>, <y.2f>, <z.2f>, <map>, <name>`) with auto-load on boot & auto-save on edit; add `MARK_HOOK`/`MARK_FREECAM`/`MARK_BROWSER`, OSK rename, axis steppers, `markers_goto`, per-marker toggle/delete, 24-segment ring & 3-edge prism beam.
    3. **Delete `src/features/views/world_views.{hpp,cpp}` and create 8 modular `Feature`s** registered in `src/features/registry.cpp` (all rendering via `Overlay3D` + `SceneDepth`, all memory via `game::active_env()`):
       - `enemyhp.{hpp,cpp}`: 1920x1080 `OverlayBar` with drain trail, `scene_depth` occlusion, `enemy_hp_xray`, HP-drop logging.
       - `airwall.{hpp,cpp}`: Precomputed wall/cylinder geometry & bounds, Link penetration depth (`W_AIRWALL` query) + `AW_INSIDE` highlight, filters (`airwalls_push`/`block`/`all`/`xray`), Link `GpuOccluder`.
       - `voidmap.{hpp,cpp}`: Live `VolumeStats` 8-level sparse octree walker (`voxel_mgr_ptr`) + cell cache, Probe A & C 64-Fibonacci-ray shift grid filled quads (`OverlayQuad`), mapped ground edges, deadly columns, 8-unit Probe C ring, void areas, outer bounds, status text (uses `game/phive::ground_cast`).
       - `hitview.{hpp,cpp}`: Walks `hknpWorld` 0 & 1 via `game/phive`, renders `hknpConvexShape` spheres/capsules/polytopes + `ExplodeBlast` + Link shield guard arc, classifies `HV_ATTACK/BUMP/INVINCIBLE/HURT/PICKUP`, supports `OFF/OUTLINE/FILL`, `hitview_link_only`, `hitview_xray`, per-actor dynamic browser, and `hitlist`/`hitparts` remote cmds.
       - `interactview.{hpp,cpp}`: Live `ACTOR_MODEL_BOX` (`+0x3B8`) + `AttentionSender` disabled bits, 40-ray composite `IA_FAN/CYLINDER_FAN/SPHERE/BOX` uptake + break regions, swinging door half-disc + `W_DOOR_CLOSE` + force open/close, target/candidate highlight, per-actor dynamic menu.
       - `guardview.{hpp,cpp}`: Guard detection via param hash `0x6160B32A`, `QueryModelGetBoneMatrix34f` head bone, `AlertMode`/`CloseToPlayer`/`BSA_BRAIN_VERB`, 25-ray LOS-clipped sight polygons (`OverlayTri` via `game/phive::ground_cast`), patrol `data_rails` + `WaitFrame` stops, per-guard dynamic menu.
       - `drownview.{hpp,cpp}`: BSA drowning controllers (Kokko/Dog/Horse), `WarpPos`/`home`/`last_landing`, respawn rings, watch/lock state for `W_DROWN`/`W_FADE_OUT`/`W_RESPAWN*`, `drown`/`aidump` remote cmds.
       - `trail.{hpp,cpp}`: 1440-step substeps + Havok `cucco_body` tracking, bounce detection (`|dv| >= 20` discs + normals), jump & target diamond markers, per-Cucco `InstanceId` persistence across memfile reloads.
    4. **Host tests:** Port `master:tests/js_height.c` (`tests/test_js_height.cpp`), expand `tests/test_markers.cpp` (CSV + malformed lines), add host tests for `airwall`/`voidmap`/`hitview`/`watches`.
  - **Files:** `src/features/views/{watches,markers,enemyhp,airwall,voidmap,hitview,interactview,guardview,drownview,trail}.{hpp,cpp}`, `src/features/registry.cpp`, `tests/test_{js_height,markers,parity5}.cpp`.

- [ ] **PT-19I — Layer 5 (`features/debug/`) Dissolving `debug_tools.cpp` into 9 Bolt-On Features**
  - **Why:** `debug_tools.cpp` (254L monolith) has non-functional stubs (`freecam` never writes to the camera, `flaglog` is an unused bool, `frametrace` logs Link pos, `memview`/`placer`/`actorsmenu` don't exist) and violates `ARCHITECTURE.md §2, §4.5`.
  - **How to implement (delete `src/features/debug/debug_tools.{hpp,cpp}` and register 9 clean `Feature`s in `src/features/registry.cpp`):**
    1. `freecam.{hpp,cpp}`: Hooks render camera vtable slots 4 & 11 via `game/camera` (float `+0x38/+0x44` & double `+0x60/+0x78` eye/at + fallback `own_matrix`), requests `freecam_game` via `Feature::on_input`, L3 Link-control toggle, Y follow-Link offset, A snap behind Link, R3 hide UI, `CMD_FREECAM`, `watches_in_free_camera`, remote steering.
    2. `placer.{hpp,cpp}`: 3D cursor steered via shared `game/camera::SteerState` + `game/phive::ground_cast` terrain snap (`MODE_PLACE`/`MODE_LOOK`/`MODE_EXPLORE` with `data_places`), `actors_near` hover + auto lock-on, L/R facing/kind, d-l/r cycle, A spawn/goto/warp, Y kill, R3 hide UI, `Overlay3D` beam/rings/arrow + `GuideFrame`, `explorer_take_link` setting.
    3. `actors_menu.{hpp,cpp}`: Dynamic `debug > actors` browser, `look at` kind filter, `quick spawn` (with child/adult age & owned+calmed Epona), OSK-filtered 5-row `actornames` + equipment search, spawn-where toggle, remove spawned, `kill` + 30-frame `death_watch` fallback, async `actor_spawn_poll`.
    4. `memview.{hpp,cpp}`: Dynamic `debug > memory` 12×8-byte hex viewer/editor using `MultiPartRowData`, 5 views (`byte/halfword/word/float/pointer`), inline hex addr + page d-l/r, `go to` domains (`main`, `sloperinaGZ`, `link`, `camera`, `gamedata`, `save strings`), `IMemory` R|W digit edit, watch creation from row, pointer follower.
    5. `flaglog.{hpp,cpp}`: Diffs non-resetting `GameData` (`GD_FIELD_RESET_BITS`) + `String64` across `on_frame` and `on_frame_end` (`game` vs `sloperinaGZ`), records `AutoSaveMgr` Link state + `platform::now_calendar()` to streaming CSVs (`sd:/sloperinaGZ/flaglog/{flags-NNN.csv, PlayerStatusChanges.csv, StoryEvents.csv}`), ring filter, throttled notices, and 3 settings keys (`flag_log`, `flag_log_player_status`, `flag_log_story`).
    6. `frametrace.{hpp,cpp}`: Registers `NvnTraceHooks` into `render/nvn_hook` (tracking `SetRenderTargets`, 8 draw/dispatch procs, `EndRecording`, `QueueSubmitCommands`), captures 4096 events/frame + `rt_last`, streams `sd:/sloperinaGZ/dump/frametrace.txt`, handles `frametrace` & `rtlist` remote cmds.
    7. `physdump.{hpp,cpp}`: Walks `game/phive` Havok worlds, actor physics, and Link, deduplicates with a 16k open-addressed hash table, streams `sd:/sloperinaGZ/dump/<name>.phd`, handles `physdump <name>` remote cmd.
    8. `divetest.{hpp,cpp}`: `debug > tests > dive tests` (`from heights`, `while moving`) `std::variant` state machine: still-surface wait, `link_record_move` drop tables 2× each, fall/entry/peak-vy/max-depth logging + notice.
    9. `cuccotest.{hpp,cpp}`: `debug > tests > cucco tests` (`Try to Drown`) `std::variant` state machine: Kakariko well ledge setup via `position`, `A` input injection via `InputArbitrator` at `GRAB_Y = 99.72`, `drownview` state polling (3 tries).
  - **Files:** `src/features/debug/{freecam,placer,actors_menu,memview,flaglog,frametrace,physdump,divetest,cuccotest}.{hpp,cpp}`, `src/features/registry.cpp`, `tests/test_parity6.cpp`.

- [ ] **PT-19J — Build System, Architectural Audit & Dual-Build (`1.0.0` & `1.1.1`) E2E Sign-Off**
  - **Action:**
    1. Update `Makefile` (`HOST_LIB_SRCS` auto-discovery or complete list of split `game/` & `features/` files, `make nativepreview` target, `make dist` verification).
    2. Audit entire `src/` tree:
       - Zero remaining `TODO(PORT_TODO PT-19)` annotations.
       - Zero layer violations (`L2 -> L4`, `L3 -> L5`, `L4 -> L5`, circular `L5 <-> L5`) and zero direct `platform::safe_mem()` calls in `features/`.
       - Zero `.init_array`, zero unapproved `UND` symbols against `lib/imports.txt`, and zero warnings under both host `g++ -std=c++23 -Wall -Wextra -Werror` and `aarch64-none-elf-g++ 15.2.0`.
    3. Verify byte-identical `.ips` patches vs `master` for both `1.0.0` (`v65536`) and `1.1.1` (`v131072`).
    4. Run full host test suite (`make test` + `make nativepreview`) and live Lichii E2E sign-off across both `1.0.0` and `1.1.1`: GPU native UI + icons + input display, depth-tested 3D overlays across all 8 views, `.szm` v2 interop with `master`, savebackup mirror/restore/caption refresh, freecam/placer/memview/flaglog, and `tools/remote.py` script suite.
  - **Files:** `Makefile`, `lib/imports.txt`, `docs/PORT_TODO.md`, `docs/ARCHITECTURE.md`.
