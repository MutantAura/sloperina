# Code-health TODO

Tracked clean-up and refactor work for the C++23 tree, cross-referenced to [ARCHITECTURE.md](ARCHITECTURE.md).
File/line references are as of `5eeb46b` (`cpp_eh`); re-grep before editing, they drift.

Estimated total LoC reduction from sections 3–5: ~800–1,000 of ~40k handwritten lines. The main value is
consistency (one definition of each helper), host-testability, and layer hygiene rather than size.

Suggested order: **1 → 7 (P1/P3/P6 quick wins) → 4 (core additions) → 3 → 2 → 5 → 6 → 7 (P2/P4/P5)**.

---

## 1. Build & CI (do first)

- [x] **B1 — Run host tests in CI.** Added `make -j"$(nproc)" test` step in `.github/workflows/ci.yml`
  before `./docker-make dist DEBUG_INFO=`. (Runs directly on `ubuntu-latest`'s GCC 13+ because the
  `devkitpro/devkita64` image ships Debian 12's host GCC 12, which lacks C++23 `std::expected::and_then`.)
- [x] **B2 — Pin the Docker image.** `docker-make` pinned to
  `devkitpro/devkita64@sha256:1fc388c3a0d34bd2045a6dadcb1020e069d5f876a187fd705de14b4440c00282`.
- [x] **B3 — Real header dependencies.** Added `-MMD -MP` to `CFLAGS`, `CXXFLAGS`, `HOST_CXXFLAGS`, and the
  host C rule; dropped `$(HDRS)`; kept `| $(OBJDIR)/build_info.hpp` order-only; added `-MF $(@:.ok=.d) -MT $@`
  on `host_syntax` and `-include` for all `.d` files.
- [x] **B4 — Invert `HOST_LIB_SRCS`.** `Makefile` now lists `NSO_ONLY_SRCS` explicitly and derives
  `HOST_LIB_SRCS` via `filter-out`.
- [x] **B5 — Compiler/linker-assisted dead-code sweep** (completed one-off sweep):
  - `-Wunused-const-variable=2` on host found only 4 warnings: `core/types.hpp:47 kGameFps` (fixed with
    `inline`) plus the 3 already listed in X1 (`kPreActorInstanceId`, `kCompLiftable`, `kCameraMatrixOff`).
  - `-Wl,--print-gc-sections` on `ootgz.elf` surfaced candidate dead/test-only functions to review under X1:
    `game/game_patch.cpp` (`game_patch_hook_game` + `wrap_*`), `app/job_queue.cpp` (`JobQueue::cancel`),
    `render/gpu/gpu_context.cpp` (`mark_dirty`), `render/scene_depth.cpp` (`scene_depth_reset`).
- [x] **B6 — `-fno-math-errno`.** Added to `COMMON_FLAGS` and `HOST_CXXFLAGS`; dropped aarch64 inline asm in
  `fast_sqrtf` (`core/math.hpp`) and unified direct `__builtin_sqrtf` call sites (`airwall.cpp`,
  `watches.cpp`, `freecam.cpp`, `memfile.cpp`, `actors.cpp`) onto `fast_sqrtf`. Import allowlist verified.
- [x] **B7 — Layer check.** Added `check-layers` target run by `make test` (temporarily allowlists the 3
  R1-tracked `features -> platform/svc.hpp` includes in `interactview.cpp`, `debuginfo.cpp`, `memview.cpp`).
- [ ] **B8 — CMake migration (deferred; tooling benefit, not LoC).** Design notes:
  - Two configure presets — `switch` (toolchain file for `aarch64-none-elf-*`, `-nostdlib`, custom linker
    script) and `host` (tests, `mkips`, `nativepreview`) — plus a workflow preset that builds both. CMake has
    one toolchain per build tree, so the Switch tree gets `mkips` via either the host preset's output path
    (`-DGZ_MKIPS=…`) or `ExternalProject_Add`.
  - Alternative that removes the host compiler from the Switch build: `builds.hpp` is fully `constexpr`, so
    a TU can build the IPS byte image as a `constexpr std::array<u8, N>` in a named section and
    `objcopy -O binary --only-section=.ips.<build_id>` extracts it. Needs `mkips.cpp`'s writer logic made
    `constexpr` (it already uses `core/binary.hpp`).
  - Targets per layer (`gz_core` INTERFACE, `gz_platform`, `gz_game`, `gz_render`, `gz_app`, `gz_features`)
    built as OBJECT libraries for the NSO and STATIC libraries for the host. Target links alone cannot stop
    `#include "platform/svc.hpp"` while everything shares the `-Isrc` root: move `svc.hpp`, `got.hpp`,
    `nn_sdk.hpp`, `libc_imports.hpp` under a separate include root (e.g. `src/platform/sys/`, added only to
    `gz_platform`/`gz_game`/`gz_render`/`gz_app` PRIVATE include dirs) to make violations a compile error.
  - `.init_array` and import-allowlist checks move from inline awk (`Makefile:100-109`) to a
    `scripts/check_elf.sh` called by `add_custom_command(TARGET ootgz POST_BUILD …)`; `elf2nso` and the
    `dist` staging become custom commands / an install step.
  - `obj/build_info.hpp` → `add_custom_command` with an always-run stamp, writing only on change.
  - Gains: correct incremental deps, `compile_commands.json` (clangd in VS Code), CTest (`ctest -j`,
    filtering, VS Code test explorer), `CMAKE_CXX_CLANG_TIDY`. Check the pinned devkitA64 image ships
    `cmake` and `ninja`; otherwise derive an image.
- [ ] **B9 — Host test framework.** Tests are `assert` + `main()` (first failure aborts the binary, no
  filtering). Adopt **doctest** (single header, host only, never linked into the NSO); with B8, register via
  `doctest_discover_tests`.
- [ ] **B10 — clang-tidy pass** on `compile_commands.json` (from B8, or `bear -- make test`):
  `modernize-loop-convert`, `modernize-use-nodiscard`, `readability-redundant-*`, `misc-unused-*`,
  `bugprone-*`. Run on host config only.
- [x] **B11 — Parallel builds in `docker-make`.** Defaults to `-j$(nproc)` inside the container when no `-j`
  flag is present in `$@`.
- [x] **B12 — Archive `HOST_LIB_OBJS` into `libhost.a`.** `Makefile` builds `$(OBJDIR)/host_lib/libhost.a`
  with `ar rcs` and links each test binary against it.
- [x] **B13 — Avoid repeated `$(shell ...)` in `PACKAGE_VERSION`.** Guarded with
  `ifeq ($(origin PACKAGE_VERSION), undefined)` + `:=`.
- [x] **B14 — Optional `-g` in NSO builds + `-flto=auto` benchmark.**
  - Added `DEBUG_INFO ?= -g` (`Makefile`) and passed `DEBUG_INFO=` in CI `dist`.
  - Added opt-in `LTO ?=` hook. Benchmark with `LTO=-flto=auto`: `.text` shrank **20.4%** (`936 KiB` →
    `745 KiB`, `subsdk9` `1.2M` → `1.1M`) and passed `.init_array` + `lib/imports.txt` checks; surfaced one
    `-Wstringop-overflow=` warning in `app/remote_game.cpp:238` (`trace_text` → `StringSink::append`) to
    inspect before enabling LTO by default.
- [ ] **B15 — Link-time guards for `.fini_array` and `.data` bloat.** Pair with P1 and P3 in
  `Makefile:98-109`:
  - Reject non-empty `.fini_array` with the same `readelf -S` check used for `.init_array`.
  - Add a guard checking `nm -S` for any non-generated `.data` symbol `> 4096` bytes (or total non-generated
    `.data` above budget) so accidental non-zero default initializers can't silently push large structs out
    of `.bss` again.

Not recommended: **ETL** (containers hold internal pointers → non-zero init → `.data`, conflicts with the
`.bss`/`constinit` rules in §1.2/§6.1) and **{fmt}** (`FMT_THROW` paths call `abort` under
`-fno-exceptions`, locale/`std::string` dependencies; fights `lib/imports.txt`). M3 covers the need.

---

## 2. ARCHITECTURE.md corrections

- [ ] Feature count is 39, not 37 (`:8`, `:175`, `:176`, `:554`). After X6 the array size is deduced.
- [ ] §4.2 lists `savepos.c` as "(removed)", but `src/features/views/savepos.{hpp,cpp}` is a registered
  feature (AutoSaveMgr slot view + safety search). Add it to the §2 tree and §4.5.
- [ ] Add undocumented files to §2: `app/remote_game`, `app/remote_menu`, `app/remote_debug`,
  `features/debug/debuginfo`, `render/overlay_palette.hpp`, `render/gpu/gpu_hud_internal.hpp`,
  `tests/fakes/fake_svc.hpp`.
- [ ] Remove port history: §4 (C→C++ file mapping, ~110 lines), §5 (staged port plan, ~70 lines), and the
  "eliminate ~15–22% C ceremony (469 menu callbacks…)" framing in §1.1 and §3.5. Git history keeps them.
- [ ] §6.4: either fix via R1 or record the three features calling `svc::query_memory` directly.
- [ ] After B8, replace the Makefile description in §3.6/§6.3 (`HOST_LIB_OBJS`, `.SECONDARY`).

---

## 3. Dead / redundant code & comments

- [ ] **X1 — Unreferenced constants** (each grep-verified to occur only at its definition):
  `render/ui_theme.hpp:9 kBandLightRgb`, `render/nvn_types.hpp:108 kNvnPoolCpuCached`,
  `render/cpu_ui.hpp:23 kWrench`, `render/game_font.hpp:27 kBtnPower`, `:29 kHome`, `:44 kGear`,
  `:47 kArrowUp`, `:50 kTriforce`, `game/camera.cpp:14 kCameraMatrixOff`,
  `features/saves/memfile_actors.cpp:48 kPreActorInstanceId`, `:56 kCompLiftable`.
  The font/icon codes may be worth keeping as a documented glyph table; decide per item. Run B5 for
  unreferenced functions (the grep sweep did not cover them exhaustively).
- [ ] **X2 — Redundant `core/` API.**
  - `StringSink::append_uint_padded` (`core/string.hpp:92`, 12 uses / 5 files) ≡ `append_int_padded(v, w, '0')`.
  - `StringSink::append_hex_padded` (`:96`, 9 uses / 4 files) ≡ `append_hex(v, w, upper)`.
  - `gz::clamp` / `clampf` (`core/math.hpp:73-78`, 50 uses) ≡ `std::clamp` (`<algorithm>`, constexpr,
    header-only, same semantics). Also remove local copies: `markers.cpp:94 clamp_i32`,
    `game_image.cpp:151 clamp01` (keep as a one-liner over `std::clamp` if it reads better).
  - `abs_f` / `abs_d` (49 uses): `std::abs` is constexpr for floating types in C++23; confirm constant-
    evaluated call sites still compile with host GCC 13 before switching (see ARCHITECTURE.md §6.1).
  - `FixedString`'s six forwarding appenders (`core/string.hpp:201-206`) collapse to one `cat` forwarder
    once M3 lands.
- [ ] **X3 — `kPi` defined 7×** with three precisions: `hitview.cpp:48`, `interactview.cpp:52`,
  `drownview.cpp:84`, `actors_menu.cpp:35`, `placer.cpp:58` (f32), `position.cpp:25` (f64),
  `render/overlay3d.cpp:9`. Replace with `std::numbers::pi_v<f32>` / `std::numbers::pi` (`<numbers>`).
- [ ] **X4 — Local duplicates of `core/` helpers.**
  - `hitview.cpp:229-233` `dot`/`cross` → `Vec3::dot`/`Vec3::cross`.
  - `hitview.cpp:220`, `guardview.cpp`, `app/remote_debug.cpp` `at<T>(buf, off)` → `load_le<T>(buf + off)`
    (`core/binary.hpp:21`).
  - `sane(f32)` (`hitview.cpp:227`, `trail.cpp:122`) and `finite3` (`drownview.cpp:167`) → `core/math.hpp`
    (`is_finite(f32)`, `Vec3::finite()`).
  - `lower()`/`starts_nocase` (`drownview.cpp:156-163`, `actors_menu.cpp:169`) → `core/string.hpp`
    (`istarts_with` next to `iequals`).
- [ ] **X5 — Feature registry** (`features/registry.cpp`): replace the lazy-init flag and 39 indexed
  assignments with a constant-initialised array.
  - Move each `constinit XFeature g_x{}` out of its anonymous namespace and declare
    `extern constinit XFeature g_x;` in the feature header.
  - `constinit std::array<Feature*, N> kRegistry{&g_cheats, &g_inventory, …};` — addresses of externs are
    constant expressions; order must stay the same (it defines menu order).
  - Keep the `x_feature()` accessors: most are called from 3–9 other files. They can become `inline` in the
    headers.
- [ ] **X6 — Port-history comments.** Rewrite to describe behaviour; keep statements that encode a
  compatibility requirement (e.g. `.szm` wire format, settings IDs) but phrase them as the requirement
  ("must stay byte-compatible with existing .szm files") rather than a reference to `master`'s C files.
  - lower layers: `game/astc.cpp:1`, `app/binds.hpp:14`, `app/lang.cpp:14`, `app/lang.hpp:24`,
    `app/remote.cpp:65`, `app/runtime.cpp:144, 289, 470`, `app/ui/builder.hpp:13`, `app/ui/menu.cpp:556`,
    `app/ui/osk.cpp:13`, `app/ui/osk.hpp:18`, `platform/buttons.hpp:17`, `platform/sd_ipc.hpp:26`,
    `render/game_image.cpp:33`, `render/game_image.hpp:10`, `render/gpu/gpu_input_display.cpp:707`,
    `render/gpu/gpu_shapes.cpp:165`, `render/gpu/gpu_context.cpp:341, 474`, `render/gpu/gpu_context.hpp:103`,
    `render/gpu/gpu_overlay3d.cpp:91, 148, 244-273`, `render/gpu/gpu_hud.cpp:150`,
    `render/gpu/gpu_menu.cpp:44, 61, 709`, `render/cpu_ui.cpp:199-200`, `render/cpu_ui.hpp:16, 18, 240`,
    `render/overlay3d.hpp:49`, `render/game_font.hpp:17`, `core/alloc.hpp:159`.
  - features: `views/watches.cpp:73`, `views/watches.hpp:16, 127`, `views/voidmap.cpp:1298`,
    `debug/debuginfo.hpp:8`, `saves/memfile.hpp:87, 368`, `link/levitate.cpp:61`,
    `link/link_menu.cpp:376, 542, 726`, `registry.cpp:52`.
- [ ] **X7 — `(void)param;` casts** in `app/feature.hpp:33-56` (and ~10 elsewhere): the build passes
  `-Wno-unused-parameter`; leave parameters unnamed instead.

---

## 4. Core additions (enablers for section 5)

- [ ] **M1 — `Vec3` operations** in `core/math.hpp`: `length()`, `length_xz()`, `normalized()` (returns
  zero vector for zero length), free `dist(a, b)`, `dist_sq(a, b)`, `dist_xz(a, b)`, `is_finite()`.
  ~41 hand-written `dx*dx + …` expressions and 46 `fast_sqrtf` calls across 19 files. Convert the `f32`/`Vec3`
  sites: `interactview.cpp:306, 311, 1106`, `guardview.cpp:255, 281, 303, 540`, `savepos.cpp:111-113`
  (delete local `distance`), `airwall.cpp:78, 266, 364, 398`, `voidmap.cpp:722, 863, 1055, 1229`,
  `cuccotest.cpp:76, 146, 215`, `trail.cpp:491`. Leave the integer grid-cell math in `voidmap.cpp:959, 986,
  1070, 1249` and the `f64` accumulation in `trail.cpp:158` as is.
- [ ] **M2 — `FixedVec` erase/find API** in `core/containers.hpp`: `erase_if(pred)` (order-preserving,
  returns count), `remove_at(i)`, `insert_evict_front(v)` (drop oldest when full), `find(pred)` → `T*`.
  Keep the type trivially destructible and all-zero (stays `.bss`/`constinit`). `std::ranges::find(v, key,
  &T::member)` then works on it (header-only; avoid `stable_sort`/`inplace_merge`, which allocate a temporary
  buffer and would trip `lib/imports.txt`). Add `begin()/end()` iteration to `RingBuf` while there.
- [ ] **M3 — `StringSink::cat(args...)`** — variadic appender dispatching on type, to replace the 904
  `append*` calls incrementally (worst: `app/remote*.cpp` with 85/44/61 calls).
  - Overloads: `std::string_view` / `const char*`, `char`, `std::integral` (excluding `bool`, which must be
    spelled explicitly), and tag types `Hex{v, width, upper}`, `Fixed{v, decimals}`, `Pad{v, width, fill}`.
  - `static_assert` on bare `f32`/`f64` so decimals are always chosen at the call site.
  - Returns total chars written; `FixedString::cat` forwards to it (replacing X2's forwarders).
  ```cpp
  out.cat("ok frames=", rt.frames_run, open ? " menu=open\n" : " menu=closed\n");
  sink.cat("0x", Hex{*v, 8});
  out.cat(Fixed{pos_.x, 2});
  ```
- [ ] **M4 — `[[nodiscard]]`** on every `Result`-returning function, starting with `platform/fs.hpp` and
  the `game/` facades (28 uses today; the `Result` alias cannot carry it). Existing intentional discards are
  already spelled `(void)fs.create_dir(...)`.

---

## 5. Push shared code into lower layers

- [ ] **R1 — Memory-region helpers in `platform/memory`.** Eight hand-rolled `svc::query_memory` loops
  (query → check size/perm → advance to `addr + size`):
  `game/game_patch.cpp:244, 262, 304`, `platform/got.cpp:61, 170`, `platform/memory.cpp:36`,
  `features/views/interactview.cpp:608, 639`, `features/debug/debuginfo.cpp:48-58`,
  `features/debug/memview.cpp:58`.
  - API: `struct Region { uptr base; usize size; MemPerms perm; u32 type; }`,
    `std::optional<Region> region_at(uptr)`, `bool is_executable(uptr)`,
    `void for_each_region(uptr from, uptr to, MemPerms need, FnRef<bool(const Region&)>)`.
  - Expose `region_at` through `IMemory` (new virtual) so `FakeMemory` / `tests/fakes/fake_svc.hpp` can serve
    it; this makes the `game_patch` scanner host-testable (ARCHITECTURE.md §6.4) and removes the three
    feature → `svc.hpp` includes (B7).
  - `got.cpp` stays on raw svc if it must run before `IMemory` exists in `DT_INIT`; give it the free function.
- [ ] **R2 — One set of guarded-read helpers.** Re-implemented in 7 views + `app/remote_debug.cpp` with three
  different validity rules:
  - `hitview.cpp:207-218` `heap_ptr` (non-null, 8-aligned, `0x10000000 < p < 0x8000000000`), `rd`, `rd_ptr`
  - `guardview.cpp:140-146` `rd` (`addr >= 0x1000`), `rd_ptr`; `app/remote_debug.cpp` `rd`, `rd_ptr`
  - `savepos.cpp:102-109` `rd`, `rd_ptr`; `voidmap.cpp:249-260` `read_ptr`, `read`;
    `interactview.cpp:134-140` `read_ptr`; `drownview.cpp:146-154` `mapped`, `ptr_at`, `u32_at`, `f32_at`
    (no guard); `trail.cpp` `ptr_at`.
  - Target: `game/env.hpp` (or `game/memread.hpp`): `read_or<T>(addr, fallback)`, `read_ptr(addr)` → `uptr`
    (0 on failure), and a separate `plausible_heap_ptr(p)` predicate. Keep the predicate explicit at call
    sites rather than folded into every read — the sites currently differ, so check each one when converting.
  - Grep for the literal guards to find stragglers: `0x1000`, `0x10000000`, `0x8000000000` appear in 12
    feature files (`cheats`, `hsstore`, `memfile`, `memfile_actors`, `savebackup`, `drownview`, `guardview`,
    `hitview`, `interactview`, `savepos`, `trail`, `voidmap`).
- [ ] **R3 — Pointer-chain helper for `game/` facades.** 165 `active_env()` calls; facades repeat
  `read_ptr(base + a) → read_ptr(+ b) → read<T>(+ c)` ladders (e.g. `game/link.cpp:14-28`; also `actors.cpp`,
  `phive.cpp`, `pouch.cpp`, `events.cpp`). Add `follow(base, {off0, off1, …})` → `std::optional<uptr>`
  (each hop non-null) and `read_at<T>(base, {offs…}, last)` on `GameEnv`. Fetch `active_env()` once per
  function. ~100–150 LoC.
- [ ] **R4 — Per-actor selection set + `actor_alive()`.** Same "choices" pattern (find by actor, toggle,
  evict oldest when full, drop dead actors) in:
  - `interactview.cpp:119, 345-377, 1212-1233`
  - `guardview.cpp:127, 338-352, 368-378, 705-722`
  - `hitview.cpp:183, 333, 891-911` (with a `parts` bitmask); likely `trail.cpp:109`.
  - Target: `PerActorSet<Entry, N>` on `FixedVec` (M2) in `core/containers.hpp` or `game/actors.hpp`.
  - `a.state >= 4 && a.state <= 5` appears at `interactview.cpp:373, 717`, `guardview.cpp:372` → add
    `game::actor_alive(const ActorInfo&)` with named state constants in `game/actors.hpp`.
  - ~35 other array+count pairs to move onto `FixedVec`: `hitview.cpp:183-196`, `interactview.cpp:100-126,
    467-474`, `guardview.cpp:127-132`, `drownview.cpp:101-135`, `voidmap.cpp:219-223`, `enemyhp.cpp:58`,
    `flaglog.cpp:127, 131`.
- [ ] **R5 — Budgeted overlay emitter + shape primitives in `render/overlay3d`.**
  - `class Emit` in `interactview.cpp:840-863` and `voidmap.cpp:1105-1131`; `hitview.cpp:518-531`
    (`line`/`triangle` over globals). All carry a line/face budget, an x-ray flag and
    `with_alpha(rgb, kXFaceAlpha)` → `BudgetedOverlay{Overlay3D&, xray, max_lines, max_faces}`.
  - Generic shapes `arc`, `circle_at`, `capsule_mesh`, `sphere` (`hitview.cpp:533-640`) and
    `ring_lines`, `band_lines`, `sight_faces` (`guardview.cpp:432-475`) → `Overlay3D` helpers.
- [ ] **R6 — SD paths and directories.**
  - The settings root is spelled two ways: `"ootgz:/sloperinaGZ…"` (18×) and `"sd:/sloperinaGZ…"` (10×);
    `platform/fs.cpp:38` rewrites `sd:` → `ootgz:`. Use `app::kSettingsDir` (`app/settings.hpp`)
    everywhere, with a `sd_path("dump/frametrace.txt")` builder.
  - Add `platform::ensure_dir_path(fs, path)` (creates each component) and replace the `create_dir` chains:
    `physdump.cpp:21-22`, `frametrace.cpp:54-55`, `markers.cpp:254`, `memfile.cpp:1018`,
    `memfile_browser.cpp:150`, `flaglog.cpp:36-38`, `savebackup.cpp:30-31, 443`.
  - `flaglog.cpp:251-277` hand-rolls open/size/write/close → `platform::append_file` (`platform/fs.hpp:195`).
- [ ] **R7 — Menu helpers in `app/ui/builder.hpp`.**
  - "environment page" skeleton (`submenu("scene").submenu("environment", …)`, hint, `back("return")`,
    `dynamic_value(status)`, `footer_rows(1)`) in `guardview.cpp:762-790`, `interactview.cpp:1323-1383`,
    `airwall.cpp:419-496`, `hitview.cpp:1026`, `voidmap.cpp:1373` → `environment_page(name, hint, body, status)`.
  - Identical "toggle by remote verb" `on_remote` bodies in the same views → a shared helper (see M5).
- [ ] **R8 — Backend-neutral menu layout (`render/menu_layout.hpp`).** Panel/row geometry and animation
  curves are re-derived in `render/gpu/gpu_menu.cpp:237-377` (`measure_menu`, `measure_text(...) + 22*fp_px`
  ×6 at `:243-268`), `render/cpu_ui.cpp`, and `host/native_ui.cpp:36-193`; `hermite`/`fade_ramp` live in
  `render/gpu/gpu_context.hpp:103` and `gpu_context.cpp:463-515`. Pure math → host tests cover GPU layout.
- [ ] **R9 — Remote argument/reply helpers** (`app/remote_args.hpp`): `ArgReader{ word(), dec(), hex(),
  f32() }` over `next_token` + `parse_*` + `value_or` (repeated at `remote_debug.cpp:125, 188, 227, 307, 309`;
  `parse_hex` at `remote_debug.cpp:68` wraps `parse_u64(s, 16)`), and `reply_ok(out, …)` /
  `reply_err(out, …)` for the 15 `ok`/`err:` prefixes (`remote.cpp:54, 155, 248, 406, 427, 458`;
  `remote_debug.cpp:95, 129, 194, 201, 232, 313`).
- [ ] **R10 — `gpu_context.cpp` quad helpers and split.** `push_rect` (`:457`), `push_rect_corners` (`:439`),
  `push_rect_outline` (`:450`), `draw_band` (`:475`), `draw_faded_strip` (`:498`) differ only in corner
  colours (`:486-489` spells out four `rgb_to_gpu(kBandDarkRgb, alpha * ax * ay)`) → one corner-colour
  helper. Split the 1,501-line file into atlas / pipeline+frame / draw units.

---

## 6. Modern C++ & structure

- [ ] **M5 — Table-driven remote dispatch.** `app/remote*.cpp` has 57 `iequals` branches
  (`remote.cpp:282-409 dispatch_line` is a 127-line ladder); 33 features open `on_remote` with
  `if (!iequals(cmd, "x")) return false;`.
  - `struct RemoteVerb { std::string_view name; bool (*run)(std::string_view args, StringSink& out) noexcept; };`
    with `constexpr std::array` tables per module and one `dispatch(table, cmd, args, out)` helper.
  - Optionally `virtual std::span<const RemoteVerb> remote_verbs()` on `Feature` instead of `on_remote`,
    which also allows generating a verb listing.
- [ ] **M6 — `std::bit_cast` / `load_le` instead of memcpy punning:** `game/events.cpp:255, 262, 263`,
  `game/actors.cpp:286`, `features/debug/memview.cpp:197-200`, `features/views/trail.cpp:211-215`,
  `features/views/voidmap.cpp:299`, `features/saves/savebackup.cpp:333-396`.
  `game/camera.cpp:188` `reinterpret_cast<u8*>(g_fake_vt)` → `std::as_writable_bytes(std::span(g_fake_vt))`.
- [ ] **M7 — `std::span` instead of pointer + length:** `hitview.cpp:649 rel_array(const u8*, u32, …)`,
  `hitview.cpp:220 at()`, `markers.cpp:250-290` (`g_io.data()`/size pairs). Add
  `platform::span_at(addr, n)` so the `reinterpret_cast` in `game_patch.cpp:251, 291` lives in one place.
- [ ] **M8 — Consistent state machines.** `features/debug/cuccotest.hpp:41-62` (enum + `frames_`, `tries_`,
  `presses_`, `press_left_`, `lost_`) and `features/link/title.hpp:27-35` (9 loose frame counters) → the
  `std::variant` + `FrameTimer` style used by divetest/remake/warp/savebackup/memfile. Keep every variant
  alternative trivially copyable/destructible (ARCHITECTURE.md §6.1).
- [ ] **M9 — Split long functions:**
  | Function | Location | Lines | Split along |
  |---|---|---|---|
  | `InventoryFeature::on_menu` | `features/link/link_menu.cpp:409-755` | ~347 | per pouch section (weapons, bows, shields, materials, key items) |
  | `emit_overlay3d_gpu` | `render/gpu/gpu_overlay3d.cpp:7-307` | ~300 | existing numbered passes (faces, lines `:91`, HP bars `:148`) |
  | `MemfileFeature::on_frame` | `features/saves/memfile.cpp:798-1002` | ~204 | one function per variant state |
  | `PlacerFeature::on_frame` | `features/debug/placer.cpp:805-1002` | ~197 | input / placement / spawn |
  | `encode_szm` | `features/saves/memfile_szm.cpp:425-609` | ~184 | header + per-section writers |
  | `rebuild_browser_page` | `features/saves/memfile_browser.cpp:268-432` | ~164 | per page mode |
  | `host/mkips.cpp main` | `:161-317` | ~156 | per build / per patch |
  | `PlacerFeature::on_ui_frame` | `features/debug/placer.cpp:1041-1192` | ~151 | |
  | `CuccoTest::on_frame` | `features/debug/cuccotest.cpp:170-320` | ~150 | with M8 |
  | `measure_menu` / `draw_row_game_icon` | `render/gpu/gpu_menu.cpp:237-377`, `:484-625` | ~140 each | with R8 |
  | `build_menu_tree` | `app/runtime.cpp:134-252` | ~118 | table of root categories |
- [ ] **M10 — Keep as is:** plain (unscoped) enums used as array indices (`hitview.cpp:106`, `trail.cpp:61`,
  `guardview.cpp:92`, `drownview.cpp:113`, `interactview.hpp:17`, `guardview.hpp:21`); `enum class` would
  only add casts.

---

## 7. Binary, RAM & runtime savings

Measured against `bin/ootgz.elf` (`5eeb46b`): `.text` `936 KiB`, `.rodata` `791 KiB`, `.rela.dyn` `351 KiB`
(14,977 relocations), `.data` `1,088 KiB`, `.fini_array` `72 B` (9 entries), `.bss` `8.59 MiB`.

- [ ] **P1 — Move ~888 KiB of accidentally-initialized globals from `.data` to `.bss`.** Over 80% of `.data`
  is zero-filled buffers pushed out of `.bss` by a handful of non-zero default member initializers. Zero-init
  each offending field (matching `g_menu`'s `visible_rows_ = 0` and `TripleBuffer`'s XOR pattern) and add the
  B15 link-time guard:
  - `render/overlay3d.cpp:8` `g_overlay3d_channel` (**632.2 KiB**): `Overlay3DList::fade = 1.0f` and
    `hit_fade = 1.0f` (`render/overlay3d.hpp:82-83`) defeat `TripleBuffer`'s `.bss` encoding. Default both to
    `0.0f` — `publish_overlay3d()` (`app/runtime.cpp:547-548, 560-561`) already writes both on every publish.
    (If any unit test constructs a standalone `Overlay3DList`, set `fade = hit_fade = 1.0f` in `clear()` or
    treat `fade == 0` only when explicitly set.)
  - `features/views/interactview.cpp:130` `g` (**133.6 KiB**): `Region::half = 0.01f` (`:90`),
    `Shown::front = {0.0f, 1.0f}` (`:98`), `Shown::side = {1.0f, 0.0f}` (`:99`). Default to `0.0f`; these
    arrays (`shown[kMaxActors]`, `was[kMaxActors]`) are populated before read.
  - `features/views/hitview.cpp:205` `g` (**50.3 KiB**): single `bool outline = true;` (`:197`). Flip to
    `bool no_outline = false;` (or initialize in `on_init()`).
  - `features/debug/placer.cpp:155` `g` (**22.6 KiB**): `cycle_at = -1` (`:136`), `place_at = -1` (`:140`),
    `places_at = -1` (`:143`). Store 1-based indices (`0` = none) or initialize in `on_init()`.
  - `app/remote.cpp:26` `g_remote` (**17.3 KiB**): `RemoteController::Talk::choose = -1` (`app/remote.hpp:96`).
    Store `choose_plus_one = 0` (`0` = plain talk) or set `choose = -1` when starting talk.
  - `features/views/guardview.cpp:137` `g` (**5.2 KiB**): `Guard::front_z = 1.0f` (`:106`). Zero-init;
    populated per guard on scan.
  - `features/views/drownview.cpp:141` `g` (**3.7 KiB**): `active = -1`, `last_index = -1`, `since = 1000`,
    `lock_index = -1` (`:124-126, 129`). Zero-init and set sentinels in `on_init()` (or use `bool` /
    1-based indices).
  - `render/game_image.cpp:139` `g_slots` (**2.0 KiB**): `IconMeta::box = {0, 0, 1, 1}` (`:136`). Zero-init
    and set `{0, 0, 1, 1}` when a slot is populated (or treat `box[2] == 0` as full-quad).
  - `features/saves/memfile_actors.cpp:111` `g_cucco_scratch` (**2.0 KiB**): check `MemfileCucco` default
    initializers (or fold into P5).
- [ ] **P2 — Eliminate ~11,500+ `.rela.dyn` relocations in generated C tables (~272 KiB `.rela.dyn` +
  ~165 KiB `.data` → `.rodata`).** Under `-fPIC`, every `const char*` in `src/game/generated/*.c` costs 8 B
  in writable `.data` + 24 B in `.rela.dyn` (processed by `rtld` on every launch). Top 8 tables alone =
  11,588 relocations (77% of `.rela.dyn`): `flagnames` (5,268), `actor_names` (1,856),
  `data_interact_clients` (1,241), `data_spawns` (966), `memfilefields` (794), `data_interact_actors` (615),
  `flagchoices` (429), `data_places` (419).
  - Update `tools/gendata.py` and `tools/actornames.py` to emit a single packed `const char kStrs[] = "...\0..."`
    per generated `.c` file (deduplicating identical strings) and store `uint32_t name_off` (or `uint16_t`
    where the blob is `< 64 KiB`, with `0` = empty/null) instead of `const char*`.
  - Keep existing C/C++ call sites mostly unchanged by exposing tiny `static inline const char*` accessors in
    `src/game/generated/{flagnames,actornames,memfilefields,data}.h` (`flagname()` and `flagchoice()` in
    `flagnames.h` already encapsulate the lookup).
  - Expected win: ~272 KiB removed from `.rela.dyn`, ~165 KiB moved from writable `.data` to `.rodata`,
    30–50% smaller table structs in `.rodata`, and faster `rtld` startup.
- [ ] **P3 — Eliminate non-empty `.fini_array` (9 entries).** `ZstdDict::~ZstdDict`, 5× `GameBuf::~GameBuf`,
  and 3 `_GLOBAL__sub_D_*` (`render/game_font.cpp`, `render/nvn_hook.cpp`, `features/saves/memfile.cpp`)
  register global destructors that can never meaningfully run in a Switch subsdk.
  - Add a tiny `template <typename T> class Immortal` (or `NoDestroy<T>`) in `core/alloc.hpp`: a `union { T val_; }`
    with a `constexpr` constructor and trivial empty `~Immortal() = default` (preserving `constinit` and
    `.bss` placement while suppressing `.fini_array` registration).
  - Wrap module-lifetime `GameBuf` and `ZstdDict` globals (`game/romfs.cpp:98-99`, `render/game_font.cpp:24,91,93`,
    `render/game_image.cpp:140,271`, `render/ui_shader.cpp:22`, `render/gpu/gpu_context.cpp:179,183,248`,
    `render/scene_depth.cpp:119,126`, plus `nvn_hook.cpp`/`memfile.cpp` globals).
  - Enforce `.fini_array == 0` in `Makefile` (B15).
- [ ] **P4 — Shrink `g_menu` `.bss` footprint (`2.52 MiB` → `~0.4–1.0 MiB`).** `g_menu` (`app/ui/menu.cpp:23`)
  is `kMaxMenuPages` (256) × `kMaxItemsPerPage` (64) = 16,384 `MenuItem` slots × 160 B (`app/ui/menu.hpp:22-23,
  155-175`), where `MenuItemPayload` is 112 B (dominated by `DynamicValueData`'s three `SmallFn<..., 24>` and
  `ChoiceData`'s 104 B). There are only ~142 static `.submenu()`/`create_page()` call sites (fewer unique
  pages) and most pages hold 5–15 items.
  - Quick win: measure actual peak page count via `test_settings`/`nativepreview` and tighten `kMaxMenuPages`
    (e.g. `256` → `128` saves `1.26 MiB` immediately) and shrink `SmallFn` sizes in `DynamicValueData` /
    `ChoiceData` where captures are `<= 8` or `<= 16` bytes.
  - Deeper win: store static page items in a single flat `FixedVec<MenuItem, 2048>` with `{u16 first, u16 count}`
    per `MenuPage`, plus a small fixed-size slot pool (e.g. 4–8 × 64 items) for dynamic `rebuild_page()`
    pages (browsers/actors/watches). Cuts `g_menu` to ~350–500 KiB.
- [ ] **P5 — Share or reuse static scratch buffers (~250 KiB `.bss`).**
  - `features/saves/memfile_actors.cpp:108-111` keeps `g_actor_bb_scratch` (128 KiB), `g_actor_scratch`
    (20 KiB), `g_cucco_scratch` (2 KiB), plus `g_scalar_scratch` (20 KiB) permanently in `.bss` even though
    they are only live during memfile save/load. Allocate them transiently from a shared scratch arena or
    union them with other mutually-exclusive save/load buffers.
  - `render/game_image.cpp:148-149` keeps `g_sums` (64 KiB) + `g_counts` (8 KiB) permanently in `.bss` for
    icon downsampling; reuse a shared decode scratch buffer (e.g. with `game_font.cpp`'s scratch) or compute
    per-row/tile.
- [ ] **P6 — Avoid 215 KiB full-capacity copies in `TripleBuffer::write_buf_carry()` on paused frames.**
  In `app/runtime.cpp:540-551`, `publish_overlay3d()` calls `ch.write_buf_carry()` on every paused frame,
  which executes `slots_[write_idx_] = slots_[last_idx_]` (`core/triple_buffer.hpp:26`). Because `FixedVec`
  uses default copy assignment, this copies all **215 KiB** of `Overlay3DList` (all 2,048 `OverlayLine` +
  3,072 `OverlayTri` slots) even when 0 primitives are active — and even when `g_ov_fade <= 0.0f` right
  before calling `kept.clear()` at `:546`.
  - Short-circuit `g_ov_fade <= 0.0f` in `publish_overlay3d()` before `write_buf_carry()`: grab `ch.write_buf()`,
    call `clear()`, publish once when fade reaches `0`, and skip re-publishing on subsequent paused frames
    while faded out.
  - Add a `copy_active_from(const T& src)` method on `FixedVec` (copies only `size_` active elements + `size_`)
    and use it in `Overlay3DList::copy_active_from` / `CpuUiFrame::copy_active_from` (or let
    `TripleBuffer::write_buf_carry()` call `copy_active_from` when `T` provides it via a `requires` clause).
    Cuts paused-frame copy work from 215 KiB down to only active elements (often ~200 B).
