# sloperinaGZ (`cpp_eh`) — Streamlining & C++23 Modernization Plan

This document captures the code-size, binary-size, structural, and C++23 modernization work identified after achieving feature and visual parity with `master`. Tasks are ordered from highest impact / lowest risk to deeper structural cleanups.

---

## Baseline Metrics (Current `cpp_eh`)

- **ELF section sizes (`bin/ootgz.elf`):** `text = 1,712,333 B`, `data = 7,985,968 B`, `bss = 404,800 B`
- **Compressed NSO (`bin/subsdk9`):** `924,381 B`
- **Total C++ source (`src/**/*.hpp,cpp`):** `~36,676 lines`
- **Host system unit tests (`make test`):** `14 suites` (all passing under `-Wall -Wextra -Werror`)

---

## Phase 1 — Move ~7.8 MB of `.data` Buffers to `.bss` (High Impact, Low Risk)

### Problem
A single non-zero default member initializer anywhere inside a large `constinit` struct forces the entire object out of `.bss` and into `.data` in `bin/ootgz.elf`:

| Symbol | File | Current `.data` Size | Cause |
|---|---|---|---|
| `g_memfile` | `src/features/saves/memfile.cpp` | 4,267,296 B | 4 MiB `MemfilePool` embedded inside `MemfileFeature` next to `fast_reload_ = true` and `0xFFFFu` page IDs |
| `g_menu` | `src/app/ui/menu.cpp` | 2,787,424 B | Per-page `FixedVec<MenuItem, N>` with non-zero defaults (`0xFFFFu`, `GamePic::None = -1`) |
| `g_overlay3d_channel` | `src/render/overlay3d.cpp` | 310,336 B | `TripleBuffer` stores `shared_ = 1`, `read_idx_ = 2` alongside `std::array<Overlay3DList, 3>` |
| `g_quads` | `src/render/gpu_ui.cpp` | 237,568 B | `Quad` initializes `m00 = 1.0f, m11 = 1.0f` |
| `g_cpu_ui` | `src/render/cpu_ui.cpp` | 122,112 B | `TripleBuffer` + `TextPanel` non-zero defaults |
| `g_trail` | `src/features/views/trail.cpp` | 40,376 B | Non-zero fields inside ring-buffer feature struct |

### Implementation Steps
1. **Separate `MemfilePool` backing storage:** Move the 4 MiB pool byte array out of `MemfileFeature` into a file-scope zero-initialized `alignas(16) u8 g_memfile_pool_bytes[kMemfilePoolBytes]{};` (in `.bss`) passed to `MemfilePool` on init.
2. **Make `GamePic::None = 0`:** Shift `GamePic::None` from `-1` to `0` (and `Pro = 1`, etc.) in `src/render/game_image.hpp` and update any `static_cast<i32>(pic)` indexing in `src/render/game_image.cpp` and `src/render/gpu_ui.cpp`.
3. **Flatten `MenuSystem` item storage:** Replace per-page `FixedVec<MenuItem, N>` with a single flat `.bss` `MenuItem` pool and `{u16 first_item; u16 item_count;}` ranges per `MenuPage` (or dynamic rebuild slice), and keep `MenuItem` zero-initializable.
4. **Zero-init `TripleBuffer<T>`:** Store `write_idx_ = 0`, `shared_ = 0` (meaning slot 0 is initial shared, or lazily initialize indices on first `publish()`/`acquire()`), or keep the 3-slot `std::array<T, 3>` in a separate `.bss` backing array.
5. **Zero-init `Quad`:** Default `m00 = 0, m11 = 0` (treating `0,0,0,0` as axis-aligned identity in `write_element()`) or explicitly zero-initialize `g_quads` in `.bss` and set `m00 = m11 = 1.0f` in `push_quad()`/`push_rect()`.

### Acceptance Criteria
- `llvm-size bin/ootgz.elf` reports `.data` under **250 KB** (down from 7.98 MB).
- `.init_array` remains `0` bytes; `make test` and `./docker-make` pass cleanly.

---

## Phase 2 — Consolidate Duplicated Core Helpers & Eliminate `substr` Throw Traps

### Problem
Several tiny math and string utilities are re-implemented in multiple `.cpp` files, and calling `std::string_view::substr()` in freestanding C++23 can unexpectedly pull in `_ZSt24__throw_out_of_range_fmtPKcz` (breaking `lib/imports.txt`).

### Implementation Steps
1. **Math helpers in `src/core/math.hpp`:**
   - Move `fast_sqrtf` (inline AArch64 `fsqrt` / host `__builtin_sqrtf`), `clampf`, `abs_f`, and `abs_d` into `src/core/math.hpp`.
   - Remove duplicate definitions from `src/game/camera.cpp`, `src/render/gpu_ui.cpp`, `src/features/link/levitate.cpp`, and `src/features/link/position.cpp`.
2. **String helpers in `src/core/string.hpp`:**
   - Add `constexpr std::string_view sv_slice(std::string_view sv, usize pos, usize len = npos) noexcept` (bounds-clamped, never throws). Replace remaining `.substr(...)` calls across `src/` where bounds aren't trivially proven.
   - Add `template <usize N> constexpr void copy_to_array(std::array<char, N>& dst, std::string_view src) noexcept` and replace duplicated `copy_str` lambdas in `src/app/runtime.cpp` and `src/features/views/watches.cpp`.
   - Add `StringSink::append_fixed(f64 val, int decimals)` and `StringSink::append_hex_padded(u64 val, int width)` to replace repetitive `char buf[40]; std::snprintf(...)` blocks (80+ call sites, 33 in `watches.cpp` alone).

### Acceptance Criteria
- Zero duplicate definitions of `fast_sqrt*`, `clampf`, `abs_f`, `abs_d`, `copy_str`.
- `watches.cpp` and `memview.cpp` use `StringSink` formatting helpers cleanly.

---

## Phase 3 — Modularize Oversized Translation Units

### Problem
Two files account for ~15% of the entire C++ codebase and mix unrelated concerns:
- `src/render/gpu_ui.cpp` (**3,598 lines**)
- `src/features/saves/memfile.cpp` (**1,882 lines**)

### Implementation Steps
1. **Split `src/render/gpu_ui.cpp` into focused units under `src/render/gpu/` (or `src/render/gpu_*.cpp`):**
   - `gpu_context.hpp / .cpp`: NVN device/pool/shader/atlas state, `Quad` submission (`push_rect`, `push_line`, `push_tri_2d`, `push_text`), and `gpu_ui_render()` orchestration.
   - `gpu_shapes.cpp`: SDF glyph/shape painters (checkboxes, chevrons, button badges, cursor frames, vector `gfx_icon` glyphs).
   - `gpu_menu.cpp`: Menu panel layout, Hermite cursor/box transitions, hints, and controls bar.
   - `gpu_hud.cpp`: Watches box, input display (`row`, `controller`, `minimal`) + Pro/Grip/Console geometry tables, guide bar, pause icon, and bottom-right splash/notices.
   - `gpu_overlay3d.cpp`: 3D triangles/lines, Enemy HP bars + depth probes, and world labels.
2. **Split `src/features/saves/memfile.cpp`:**
   - `memfile.cpp`: Core state machine (`save_slot`, `load_slot`, `on_frame`, `on_remote`).
   - `memfile_camera.cpp`: Camera component/state/action capture, restore, and post-load guard.
   - `memfile_browser.cpp`: SD folder browser, import/export/delete confirmation pages, and `on_menu`.
   - (Existing `memfile_szm.cpp` and `memfile_actors.cpp` remain as-is.)
3. **Deduplicate `native_ui.cpp` layout constants:** Share panel palette/spacing constants between `native_ui.cpp` (host `nativepreview`) and `gpu_menu.cpp` via a common `ui_theme.hpp` header.

### Acceptance Criteria
- No single `.cpp` file exceeds ~1,000 lines.
- `Makefile` updated for both Switch (`OBJS`) and host (`HOST_LIB_SRCS`).

---

## Phase 4 — Modern C++23 Idioms & Callback Cleanup

### Implementation Steps
1. **Replace `void* ctx` callbacks in `MenuItem` (`src/app/ui/menu.hpp`, `src/app/ui/builder.hpp`):**
   - Replace raw `void (*)(void*, ...)` + `void* ctx` pairs in `DynamicValueData` and `ToggleData` with small-buffer `SmallAction` callables (matching `ActionData`).
   - Eliminates ~30 `reinterpret_cast<void*>(static_cast<uptr>(...))` casts across `link_menu.cpp`, `memview.cpp`, and `memfile.cpp`.
2. **Data-driven `constexpr` lookup tables:**
   - Replace the 55-line `if (l.find(...) != npos)` chain in `icon_for_label()` (`src/features/link/link_menu.cpp`) with a `static constexpr std::array<std::pair<std::string_view, render::GamePic>, N>` table and a 3-line loop.
   - Convert any remaining `if`-chains mapping enum/string names to `constexpr` tables.
3. **Monadic `std::expected` / `std::optional` chains:**
   - Adopt `.and_then()` / `.transform()` / `.or_else()` in multi-step `GamePtr::read()` and `GameData::get_*()` chains (`src/game/*.cpp`, `src/features/link/*.cpp`) where it simplifies nested `if (auto x = ...; x.has_value())` pyramids.
4. **Strongly typed `enum class` choices + `std::to_underlying`:**
   - Replace raw `i32` indices for `input_display_style`, `input_display_size`, `input_display_attach`, `watches_corner`, and `memview` format with typed `enum class` values (keeping `SettingsVisitor` serialization via `std::to_underlying`).

### Acceptance Criteria
- Zero `reinterpret_cast<void*>` integer-packing casts in feature menu code.
- Clean `-Wall -Wextra -Werror` host test build and clean `./docker-make` Switch build.

---

## Verification Checklist (Run After Each Phase)

- [ ] `make test` — all 14 host system unit tests pass with `-Wall -Wextra -Werror`.
- [ ] `./docker-make` — zero warnings, empty `.init_array`, full `lib/imports.txt` compliance.
- [ ] `llvm-size bin/ootgz.elf` — confirm `.text` and `.data` reductions.
- [ ] Deploy `bin/subsdk9` to Lichii and spot-check menus, watches/input display, 3D overlays, Enemy HP occlusion, and memfiles in-game.
