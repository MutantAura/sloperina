# sloperinaGZ — C++23 Port Refactoring & Parity TODO

This document tracks architectural, modern C++23, and `master`-parity improvements identified from auditing `cpp_eh` against [ARCHITECTURE.md](ARCHITECTURE.md) and the C implementation on `master`.

Every item has a stable ID (`PT-01` .. `PT-19`) referenced in source code via `// TODO(PORT_TODO PT-XX): ...` comments.

---

## Phase 1 — Quick Safety, Runtime & `core/` Polish

- [ ] **PT-01 — Remove virtual deleting destructors & delete global `operator new`**
  - **Why:** Interfaces (`IMemory`, `IFileSystem`, `IInput`, `Feature`, `SettingsVisitor`, `IUiCanvas`) are never polymorphically `delete`d (all implementations are `constinit` statics or stack/member objects), yet `public: virtual ~IFoo() = default;` forces deleting-destructor vtable slots and the `operator delete` traps in `src/platform/runtime.cpp` (`ARCHITECTURE.md §1.2, §6.1`). Meanwhile global `operator new` is not deleted.
  - **Action:** Change interface destructors to `protected: ~IFoo() = default;` (C++ Core Guidelines C.35), remove `operator delete` traps from `src/platform/runtime.cpp`, and explicitly delete/forbid global `operator new` / `operator delete`.
  - **Files:** `src/platform/runtime.cpp`, `src/platform/memory.hpp`, `src/platform/fs.hpp`, `src/platform/input.hpp`, `src/app/feature.hpp`, `src/app/settings.hpp`, `src/render/native_ui.hpp`.

- [ ] **PT-02 — Replace `std::string_view::substr()` to delete UB `std::__throw_out_of_range_fmt`**
  - **Why:** Defining `std::__throw_out_of_range_fmt` in `namespace std` (`src/platform/runtime.cpp`) is UB per `[namespace.std]` and masks accidental throwing STL calls that `lib/imports.txt` is meant to reject (`ARCHITECTURE.md §1.2`). It is only pulled in because ~25 call sites use `.substr()`.
  - **Action:** Add a non-throwing `sv_slice(std::string_view, usize pos, usize len = npos)` helper in `src/core/string.hpp`, replace prefix checks with `starts_with()` / `remove_prefix()`, migrate all `.substr()` calls, and remove `std::__throw_out_of_range_fmt` from `src/platform/runtime.cpp`.
  - **Files:** `src/platform/runtime.cpp`, `src/core/string.hpp`, `src/core/text_formats.hpp`, `src/app/remote.cpp`, `src/platform/fs.hpp`, `src/game/build_info.hpp`, `src/render/gpu_ui.cpp`, `src/features/*`.

- [ ] **PT-03 — Use `FixedVec::pop_back()` in `MenuSystem::go_back()`**
  - **Why:** `MenuSystem::go_back()` allocates a temporary `FixedVec` and copies `N - 1` items just to pop the top entry.
  - **Action:** Replace the copy loop with `stack_.pop_back();`.
  - **Files:** `src/app/ui/menu.cpp`.

- [ ] **PT-04 — Tighten `GamePtr<T>::read` / `write` template constraint**
  - **Why:** `template <typename U = T> Result<U, MemError> read()` currently allows `GamePtr<u32>::read<f64>()` to compile by overriding `U`.
  - **Action:** Constrain `U` with `std::same_as<U, T>` (still preventing `const void&` formation on `GamePtr<void>`).
  - **Files:** `src/platform/memory.hpp`.

- [ ] **PT-05 — Fix `FixedString::assign` self-aliasing & `parse_i64` whitespace bug**
  - **Why:**
    1. `FixedString::assign(sv)` clears `buf_` before copying, silently truncating if `sv` aliases `buf_` (`ARCHITECTURE.md §6.1`).
    2. `parse_i64` strips `-`/`+` and delegates to `parse_u64`, which calls `trim_ascii()` again—accepting `"-   5"` as `-5`.
  - **Action:** Handle overlap safely in `FixedString::assign` (use `if consteval` loop + `std::memmove` at runtime); factor an untrimmed `parse_u64_core()` called by both `parse_u64` and `parse_i64`.
  - **Files:** `src/core/string.hpp`.

- [ ] **PT-06 — Clean up `SettingsVisitor` dead declarations, overloads & O(L×K) load**
  - **Why:** `load_settings_text` and `save_settings_text` are declared in `src/app/settings.hpp` with no definition; `visit_bool`/`visit_i32`/`visit_u32` could be unified overloads; and `load_settings()` traverses every feature for every INI line (O(lines × keys) virtual calls).
  - **Action:** Delete the dead declarations, unify `visit(key, T&)` overloads, and parse INI entries into a small table once before visiting features once.
  - **Files:** `src/app/settings.hpp`, `src/app/settings.cpp`.

- [ ] **PT-07 — `core/` container, allocator, endianness & concurrency polish**
  - **Why & Action:**
    1. `FixedPool` (`src/core/alloc.hpp`): start `BlockHeader` lifetime properly with `std::construct_at` / placement `new` instead of raw `reinterpret_cast` (strict aliasing / lifetime UB); consider `alloc_as<T>()`.
    2. `FixedVec` (`src/core/containers.hpp`): add `requires std::is_trivially_destructible_v<T>` (or switch to `alignas(T) std::byte` storage with `std::construct_at`/`std::destroy_at`); add `back()` and `emplace_back()`.
    3. `BitFlags<Enum>` (`src/core/containers.hpp`): currently has **0 uses**; modernize with C++23 `std::to_underlying`, add `|=`, `&=`, `~`, and adopt for `MemPerm`, `btn::*`, and NVN pool/barrier flags.
    4. `BinaryReader`/`BinaryWriter` (`src/core/binary.hpp`): assert `std::endian::native == std::endian::little` (or `if constexpr` swap) and generalize `write_be16`/`write_be32` into `template <std::integral T> write_be(T)` / `read_be<T>()` via `std::byteswap`.
    5. `TripleBuffer<T>` (`src/core/triple_buffer.hpp`): separate `write_idx_`, `shared_`, and `read_idx_` with `alignas(64)` to prevent false sharing between the game thread and NVN render thread on Cortex-A78, and add a `publish_with(fn)` helper.
  - **Files:** `src/core/alloc.hpp`, `src/core/containers.hpp`, `src/core/binary.hpp`, `src/core/triple_buffer.hpp`, `src/platform/memory.hpp`, `src/app/binds.hpp`.

- [ ] **PT-08 — Deduplicate integer formatting via `<charconv>` & `StringSink`**
  - **Why:** Hand-rolled integer-to-string loops are duplicated in `menu.cpp` (`format_i32`), `settings.cpp` (`append_i64`/`append_hex32`), and `remote.cpp` (`append_u32`), and `Feature::on_remote` hardcodes `FixedString<512>&`.
  - **Action:** Add `append_int` / `append_hex` to `FixedString` (or a non-owning `StringSink` over `std::span<char>`) backed by freestanding `<charconv>` (`std::to_chars`, zero-heap/zero-locale), delete the 3 duplicated formatters, and pass `StringSink&` to `Feature::on_remote`.
  - **Files:** `src/core/string.hpp`, `src/app/feature.hpp`, `src/app/ui/menu.cpp`, `src/app/settings.cpp`, `src/app/remote.cpp`.

---

## Phase 2 — Layer Boundaries & `GamePtr` / C++23 Monadic Adoption

- [ ] **PT-09 — Break `L2 (game/) → L4 (app/)` layer violations via `game::GameEnv`**
  - **Why:** 7 `src/game/*.cpp` files include `"app/runtime.hpp"` and call `platform::safe_mem()` directly, violating `ARCHITECTURE.md §1.3` and forcing `tests/fakes/host_stubs.cpp` to stub out `game/` functions instead of testing them with `FakeMemory`.
  - **Action:** Introduce `game::GameEnv { platform::IMemory& mem; uptr main_base; const BuildOffsets& build; }` in Layer 2, pass or bind it without referencing `app/`, and remove `#include "app/runtime.hpp"` from all `src/game/` files.
  - **Files:** `src/game/actors.cpp`, `src/game/camera.cpp`, `src/game/events.cpp`, `src/game/gamedata.cpp`, `src/game/link.cpp`, `src/game/phive.cpp`, `src/game/pouch.cpp`, `tests/fakes/host_stubs.cpp`.

- [ ] **PT-10 — Break `L4 (app/) → L5 (features/)` layer violation in `app/runtime.cpp`**
  - **Why:** `src/app/runtime.cpp` includes `"features/saves/savebackup.hpp"` solely to call `savebackup_feature().hook_game(main_base)` during `ootgz_module_init()`.
  - **Action:** Add `virtual const char* on_module_init(uptr main_base) noexcept { return nullptr; }` to `app::Feature` and iterate `feature_registry()` inside `ootgz_module_init()`.
  - **Files:** `src/app/feature.hpp`, `src/app/runtime.cpp`, `src/features/saves/savebackup.hpp`, `src/features/saves/savebackup.cpp`.

- [ ] **PT-11 — Adopt `GamePtr<T>` + C++23 `std::expected::and_then` / `transform`**
  - **Why:** `GamePtr<T>` and `GZ_TRY` currently have **0 uses** across `src/`. Meanwhile `game/` and `features/` repeat manual `read_ptr(...)` + `< 0x1000u` null-page checks, and `link_health()` / `link_magic_meter()` return raw dereferenceable `i32*` pointers.
  - **Action:** Migrate multi-level pointer chains in `game/` to `GamePtr<T>::follow()` + C++23 `.and_then()` / `.transform()`, and return `GamePtr<i32>` from `link_health()` / `link_magic_meter()`.
  - **Files:** `src/platform/memory.hpp`, `src/core/types.hpp`, `src/game/link.hpp`, `src/game/link.cpp`, `src/game/actors.cpp`, `src/game/gamedata.cpp`, `src/game/phive.cpp`, `src/game/camera.cpp`, `src/game/pouch.cpp`.

---

## Phase 3 — Compile-Time Type Safety & Declarative Ergonomics

- [ ] **PT-12 — SBO lambda `SmallAction` in `MenuBuilder` + `std::variant` `MenuItem`**
  - **Why:**
    1. `MenuBuilder` takes C-style `void (*)(void*) noexcept, void* ctx`, forcing 13 copy-pasted `mark_dirty(void*)` helpers, `const_cast<inv_item_t*>` in `link_menu.cpp`, and `void*` index bit-packing in `warp.cpp`.
    2. `MenuItem` is a fat struct holding fields for all 5 item kinds (~1.5 MiB static `.bss` across `256 × 64` items).
  - **Action:** Add a zero-heap trivially-copyable `SmallAction<16>` callable + `MenuBuilder::setting_toggle()`, and replace `MenuItem`'s mutually-exclusive fields with `std::variant<Label, Submenu, Toggle, IntRange, Choice, Action>` dispatched via `std::visit(Overloaded{...})`.
  - **Files:** `src/app/ui/builder.hpp`, `src/app/ui/menu.hpp`, `src/app/ui/menu.cpp`, `src/features/scene/warp.cpp`, `src/features/link/link_menu.cpp`, `src/features/saves/memfile.cpp`.

- [ ] **PT-13 — Replace manual `validate_build()` string list with `ReqOff` / `OptOff` types**
  - **Why:** `validate_build()` in `src/game/build_info.hpp` manually lists ~150 field names as strings; adding a field to `BuildOffsets` without updating `validate_build()`, or misspelling an `.absent` name, goes undetected.
  - **Action:** Introduce a non-default-constructible `ReqOff` (with a `consteval` non-zero check) and `using OptOff = std::optional<u32>` so the compiler enforces completeness automatically and deletes the 110-line validator.
  - **Files:** `src/game/build_info.hpp`, `src/game/builds.hpp`.

- [ ] **PT-14 — Strongly typed `GdField<T>` + generic `GameData::get` / `set`**
  - **Why:** `GameData` duplicates 5 `get_*`/`set_*` method families and takes raw `u32` hashes, allowing type/hash mismatches (e.g. `get_int` on a bool field).
  - **Action:** Introduce `template <typename T> struct GdField { u32 hash; ... }` with `GdTraits<T>` and replace parallel accessors with `gd.get(field)` / `gd.set(field, val)`.
  - **Files:** `src/game/gamedata.hpp`, `src/game/gamedata.cpp`.

- [ ] **PT-15 — Add checked `call_game<Ret(Args...)>` & typed `got_hook<Fn>()`**
  - **Why:** ~20 call sites repeat ad-hoc `using FooFn = ...; reinterpret_cast<FooFn>(main_base + off)(...)`, and `got_hook` takes untyped `void*` / `void**` returning `const char*`.
  - **Action:** Add a `call_game<Sig>(main_base, offset, args...)` template in `src/game/` and template `platform::got_hook<Fn>()` returning `Result<Fn, GotError>` so replacement/fallback/trampoline signatures are compile-time verified.
  - **Files:** `src/platform/got.hpp`, `src/platform/got.cpp`, `src/game/pouch.cpp`, `src/game/events.cpp`, `src/game/phive.cpp`, `src/features/saves/memfile.cpp`, `src/features/saves/savebackup.cpp`.

- [ ] **PT-16 — Migrate generated data tables to `constexpr` C++ & template `WatchType` dispatch**
  - **Why:** `src/game/generated/*.c/.h` still expose C `extern const T arr[]; extern const int n_arr;` pairs requiring raw index loops and `const_cast`; `watches.cpp` duplicates 9-case `switch (w.type)` blocks for locking and formatting.
  - **Action:** Update `tools/gendata.py` and `tools/actornames.py` to emit `inline constexpr std::array` / `std::span` headers (`ARCHITECTURE.md §2, §4.2`), and add a `dispatch_watch(WatchType, auto&& fn)` helper in `watches.cpp`.
  - **Files:** `src/game/generated/data.h`, `tools/gendata.py`, `tools/actornames.py`, `src/features/views/watches.cpp`.

---

## Phase 4 — RAII Resource Ownership & Render Layer Typing

- [ ] **PT-17 — RAII `GameBuf` & `ScopedHandle` / `ScopeExit` guards**
  - **Why:** `romfs_read`, `romfs_read_zs`, `zstd_decompress`, `ui_shader.cpp`, `game_font.cpp`, and `memfile.cpp` manage raw owning `u8*` pointers via manual `free()` / `pool_.free()`, `fs.cpp` repeats `CloseFile`/`sd_ipc_close` across 9 error paths, and `events.cpp` manually runs sub-object destructors.
  - **Action:** Add move-only `GameBuf` (over `aligned_alloc`/`free`) and `template <typename H, auto CloseFn> class ScopedHandle` (plus `ScopeExit`) in `src/core/alloc.hpp` and adopt across all owning sites (`ARCHITECTURE.md §3.1, §3.2`).
  - **Files:** `src/core/alloc.hpp`, `src/platform/fs.cpp`, `src/game/romfs.hpp`, `src/game/romfs.cpp`, `src/game/zstd.hpp`, `src/game/zstd.cpp`, `src/game/events.cpp`, `src/features/saves/memfile.cpp`, `src/render/ui_shader.cpp`, `src/render/game_font.cpp`, `src/render/gpu_ui.cpp`, `src/render/nvn_hook.cpp`.

- [ ] **PT-18 — Type-safe `NvnStorage<Tag, Size, Align>`, shared `NvnApi`, and `IUiCanvas` resolution**
  - **Why:**
    1. Untyped `NvnObj` (`u8[0x400]`) and `void*` NVN proc parameters enabled the `NVNvertexAttribState` size bug (`ARCHITECTURE.md §6.2`).
    2. `NvnFns` (`nvn_hook.cpp`) and `GpuNvn` (`gpu_ui.cpp`) duplicate NVN proc loading.
    3. `IUiCanvas` (`native_ui.hpp`) is only used by the 65-line toy `CpuCanvas`; `GpuUi` doesn't implement it.
  - **Action:** Define tagged `NvnStorage<Tag, Size, Align>` aliases (e.g. `NvnVertexAttribState` = 4B, `NvnVertexStreamState` = 8B), consolidate proc loading into one shared `NvnApi` struct, and either make `GpuUi` implement `IUiCanvas` (extending it for feathered bands/lines so `host/nativepreview` shares layout code) or remove the unused `IUiCanvas` abstraction.
  - **Files:** `src/render/nvn_types.hpp`, `src/render/nvn_hook.cpp`, `src/render/gpu_ui.cpp`, `src/render/native_ui.hpp`, `src/render/native_ui.cpp`.

---

## Phase 5 — Feature Parity Audit Against `master` (C Version)

- [ ] **PT-19 — Close remaining functional parity gaps vs `master`**
  - **Why:** `cpp_eh` (~13k non-generated LOC) is significantly thinner than `master` (~58k LOC) in several subsystems beyond what C++ deduplication accounts for.
  - **Action:** Audit and port remaining functionality where full parity with `master` is desired:
    - `src/features/saves/savebackup.cpp` (47 lines vs `master` `savebackup.c` 1,264 lines: SD mirror, named/numbered archives, caption refresh).
    - `src/features/saves/memfile.cpp` (355 lines vs `master` `memfile.c` 5,783 lines: actor/Blackboard/held-actor/Cucco capture & restore).
    - `src/features/views/world_views.cpp` (320 lines vs `master`'s `hitview`/`voidmap`/`airwall`/`guardview`/`interactview`/`drownview`/`enemyhp`: Havok shapes, voxel raycast voidmap, guard vision cones, drowning timers).
    - `src/features/debug/debug_tools.cpp` (254 lines vs `master`'s `actorsmenu`/`memview`/`placer`/`freecam`/`physdump`/`flaglog`/`frametrace`).
    - `src/game/pouch.cpp` (multi-frame `JobQueue` mutations & equip routines).
    - `src/render/native_ui.cpp` & `src/host/nativepreview.cpp` (PC panel preview parity).
  - **Files:** `src/features/saves/savebackup.cpp`, `src/features/saves/memfile.cpp`, `src/features/views/world_views.cpp`, `src/features/debug/debug_tools.cpp`, `src/game/pouch.cpp`, `src/render/native_ui.cpp`.
