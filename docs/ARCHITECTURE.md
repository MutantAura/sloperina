# sloperinaGZ — C++23 Architecture & MVP Port Plan

This document specifies the clean-slate **C++23** architecture implemented on `cpp_eh` for **sloperinaGZ**, designed from first principles for a freestanding Nintendo Switch 2 AArch64 Horizon NSO (`subsdk9` / `subsdk1`) with native C++ interop against the game's engine and `nn::` SDK.

It documents:
1. Toolchain, freestanding C++23 rules, and ABI guarantees.
2. Codebase directory layout and strict 6-layer dependency boundaries.
3. Detailed design of every layer and how the 37 modular features bolt onto the core.
4. Mapping of the original C modules into the C++23 layout.
5. Phased bring-up milestones and engineering insights learned during the port.

---

## 1. Design Principles & Freestanding C++23 Contract

### 1.1 Why C++23 Here
- **Native C++ game interop:** Nintendo's `sdk` and the game's `main` are C++. Declaring `namespace nn::fs`, `namespace nn::hid`, `namespace nn::time`, and `namespace nn::swkbd` lets the compiler emit exact Itanium C++ ABI symbols with zero hand-mangled `_ZN2nn...` strings, and lets reverse-engineered engine objects (`Actor`, `GameDataMgr`, `PouchMgr`, `hknpMotion`) be wrapped in typed facades with `static_assert` layout verification.
- **Zero-cost abstractions over raw memory and state:** `std::expected`, `std::span`, `std::string_view`, `std::variant`, `consteval` offset validation, RAII scoped guards, operator-overloaded 3D math (`Vec3`, `Mat34`, `Mat44`), and non-capturing/small-buffer lambdas eliminate the ~15–22% C ceremony (469 menu callbacks, manual string/buffer helpers, repetitive `sys_mapped` checks, hand-rolled tagged unions) without adding runtime overhead.
- **Verified toolchain:** `devkitpro/devkita64:latest` ships **`aarch64-none-elf-g++ 15.2.0`**, which has complete C++23 language and freestanding library support.

### 1.2 Compiler, Linker & Runtime Rules
The module remains a freestanding, zero-runtime Horizon shared object (`-shared -nostdlib -nostartfiles`) with three page-aligned segments (`text`, `rodata`, `data+bss`), `MOD0` header, and `DT_INIT = ootgz_module_init`.

| Rule | Flag / Mechanism | Rationale |
|---|---|---|
| Standard | `-std=c++23` | `std::expected`, `deducing this`, `if consteval`, `std::to_underlying`, `std::byteswap`, `<bit>`, `<span>`. |
| No exceptions / RTTI | `-fno-exceptions -fno-rtti` | No unwind tables (`-fno-unwind-tables -fno-asynchronous-unwind-tables`), no `__cxa_throw` / `libstdc++` runtime dependency. |
| No static init guards or atexit | `-fno-threadsafe-statics -fno-use-cxa-atexit` | Eliminates `__cxa_guard_acquire` / `__cxa_atexit` imports; safe during `DT_INIT`. |
| Explicit initialization only | **`constinit` globals + explicit `init()`** | Never rely on `.init_array` running before/after `DT_INIT` under Horizon `rtld`. Build check rejects non-empty `.init_array` in `ootgz.elf`. |
| No hidden heap allocations | Delete global `operator new` / `operator delete` | Forces every dynamic allocation to name its allocator explicitly (`BssPool`, `ScratchArena`, or `GameHeap` backed by `main`'s `aligned_alloc`/`free`), preventing silent `nnMain` heap exhaustion. |
| Strict import allowlist | `lib/imports.txt` check on `ootgz.elf` | Keeps the existing link-time guarantee that every `UND` symbol is verified exported by `main` or `sdk` on both `1.0.0` and `1.1.1`. |
| Safe `sdk` libc imports | Expand `lib/imports.txt` only with **ABI-safe pure functions** | `sdk` (musl-based) exports `strcmp`, `strncmp`, `strcasecmp`, `memcmp`, `memchr`, `strchr`, `strrchr`, `strstr`, `strnlen`, `strtol`, `strtoul`, `strtof`, `strtod`, `sscanf`, `qsort`, `sqrtf`, `fmodf`, `powf`, `acosf`, `asinf`, `atanf`, etc. **Never** import functions whose types differ between devkitA64's newlib headers and Nintendo's musl `sdk` (`FILE*`, `struct stat`, `struct tm`, `errno`, `pthread_*`, `<ctype.h>` macros). |
| No throwing STL accessors | Forbid `.value()` / `.at()` on `std::expected`, `std::optional`, `std::span`, `std::array` | Calling throwing accessors pulls in `std::__throw_*` from `libstdc++` (caught immediately by the `lib/imports.txt` link check). Wrap `std::expected` / `std::optional` or use checked helpers (`has_value()` + `*x`, `value_or()`). |

### 1.3 Strict Dependency Direction (6 Layers)

```mermaid
flowchart TD
    L0["Layer 0: core/ (pure C++23, zero OS/game deps)"]
    L1["Layer 1: platform/ (Horizon OS, svc, nn::, GOT, SafeMem, SD)"]
    L2["Layer 2: game/ (OoT Switch 2 ABI, offsets, typed engine facades)"]
    L3["Layer 3: render/ (NVN2, GPU/CPU UI, fonts, images, 3D overlay)"]
    L4["Layer 4: app/ (frame loop, Feature registry, declarative UI, binds, settings, remote)"]
    L5["Layer 5: features/ (bolt-on practice & debug features)"]
    L6["Layer 6: host/ & tests/ (mkips, nativepreview, host unit tests)"]

    L1 --> L0
    L2 --> L1
    L2 --> L0
    L3 --> L2
    L3 --> L1
    L3 --> L0
    L4 --> L3
    L4 --> L2
    L4 --> L1
    L4 --> L0
    L5 --> L4
    L5 --> L3
    L5 --> L2
    L5 --> L0
    L6 --> L5
    L6 --> L4
    L6 --> L2
    L6 --> L0
```

**Golden rule for testability:** `core/`, `game/` domain logic, `app/`, and `features/` access memory, filesystem, and input through lightweight typed interfaces (`platform::IMemory`, `platform::IFileSystem`, `platform::IInput`). On Switch 2 these resolve to zero-overhead direct Horizon implementations (or compile-time policy/singletons); on host (`x86_64`) unit tests inject fakes directly—eliminating `#include "../src/ootgz/foo.c"` test hacks.

---

## 2. Target Codebase Layout

**Branch & replacement strategy:** Work happens exclusively on the `cpp_eh` branch (never touching `master` or other branches) as a **wholesale replacement** of `src/ootgz/` with the layered tree directly under `src/`. The original C implementation remains intact in git history (`master` and pre-cutover commits) for reference during porting. `./docker-make` / `make` continue producing the exact same `bin/subsdk9` and `bin/<build_id>.ips` outputs and `dist/` install trees.

```text
src/
├── core/                         # Layer 0: Pure freestanding C++23 utilities (host + Switch)
│   ├── types.hpp                 # u8..u64, i8..i64, f32, f64, usize, Result<T, E>, NonCopyable
│   ├── math.hpp                  # Vec2, Vec3, Vec4, Mat34, Mat44, Quat, clamp, angles, projection
│   ├── string.hpp                # FixedString<N>, StringBuilder, StrView helpers, case-fold, parse
│   ├── containers.hpp            # FixedVec<T, N>, RingBuf<T, N>, BitFlags<E>, FlatMap<K, V, N>
│   ├── alloc.hpp                 # Allocator concept, FixedPool (4 MiB BSS pool), ScratchArena, GameHeap
│   ├── binary.hpp                # BinaryReader / BinaryWriter (bounds-checked LE ser/de)
│   ├── text_formats.hpp          # IniReader/Writer, MiniJsonReader, LineTokenizer
│   ├── hash.hpp                  # constexpr MurmurHash3_32 (compile-time GameData field hashes!)
│   ├── triple_buffer.hpp         # Lock-free game-thread -> render-thread TripleBuffer<T>
│   ├── state_machine.hpp         # Tagged-state stepper & FrameTimer helpers
│   └── jump.hpp                  # Longjmp escape hatch for C third_party (zstd, stb_truetype)
│
├── platform/                     # Layer 1: Horizon OS & Switch 2 runtime boundary
│   ├── crt0.S                    # MOD0 header & __nx_module_runtime
│   ├── runtime.cpp               # Minimal C++ ABI stubs (__cxa_pure_virtual, deleted global new)
│   ├── svc.hpp / svc.cpp         # Inline AArch64 SVCs (QueryMemory, Sleep, GetInfo, OutputDebugString, cntpct)
│   ├── log.hpp / log.cpp         # Prefixed svcOutputDebugString + in-memory ring buffer for UI log
│   ├── memory.hpp / memory.cpp   # IMemory, SafeMem (cached svcQueryMemory), GamePtr<T> / GameSpan<T>
│   ├── got.hpp / got.cpp         # ELF MOD0 / .dynamic / GOT hooker & export lookup
│   ├── nn_sdk.hpp                # Real C++ declarations for nn::fs, nn::hid, nn::time, nn::swkbd
│   ├── fs.hpp / fs.cpp           # IFileSystem, SdFs (nn::fs native/debug mount + kaiHEN fallback)
│   ├── sd_ipc.hpp / sd_ipc.cpp   # Minimal CMIF client for kaiHEN homebrew SD API
│   ├── input.hpp / input.cpp     # IInput, NpadInput (GOT-hooked nn::hid::GetNpadStates + masking)
│   ├── swkbd.hpp / swkbd.cpp     # Switch system keyboard (nn::swkbd)
│   └── libc_imports.hpp          # Explicit extern "C" decls for ABI-safe sdk libc functions
│
├── game/                         # Layer 2: OoT Switch 2 ABI, assets & typed engine facades
│   ├── build_info.hpp            # BuildOffsets struct + consteval completeness validator
│   ├── builds.hpp                # 1.0.0 & 1.1.1 BuildOffsets tables (shared with host mkips)
│   ├── patch_abi.hpp             # Shared IPS patch magic/version & lock/patch bit constants
│   ├── romfs.hpp / romfs.cpp     # Reading "content:" RomFS files + zstd & ASTC decoders
│   ├── zstd.hpp / zstd.cpp       # C++ wrapper around third_party/zstd_decompress
│   ├── astc.hpp / astc.cpp       # ASTC 4x4 LDR decoder
│   ├── gamedata.hpp / .cpp       # Typed GameDataMgr facade (Bool/Int/Float/Enum/String64/Vec3, consteval hashes)
│   ├── link.hpp / .cpp           # Link actor, health/rupees/magic/age, camera & frame counter
│   ├── actors.hpp / .cpp         # ActorMgr traversal, Actor facade, Life/Blackboard/Handle resolution
│   ├── pouch.hpp / .cpp          # PouchMgr direct calls & multi-frame inventory mutations
│   ├── events.hpp / .cpp         # EventMgr request builder/submitter, flow inspection, force-skip
│   ├── camera.hpp / .cpp         # World/view/projection extraction & camera component access
│   ├── phive.hpp / .cpp          # Phive PhysicsMgr, Havok world traversal, raycasts, CCT body/property
│   ├── pause_mgr.hpp / .cpp      # PauseMgr bitmasks & request counts
│   ├── safety_mgr.hpp / .cpp     # GameSafetyMgr vtable lookup & applied safety settings
│   ├── save_pos.hpp / .cpp       # AutoSaveMgr slots & safe-position search
│   ├── nav_state.hpp / .cpp      # UIMgr message window & active screen inspection
│   ├── game_patch.hpp / .cpp     # Runtime RomFS/pack file patching framework
│   └── generated/                # Generated by tools/gendata.py & tools/actornames.py (constexpr tables)
│       ├── data.hpp / .cpp
│       ├── flagnames.hpp / .cpp
│       ├── actornames.hpp / .cpp
│       └── memfilefields.hpp / .cpp
│
├── render/                       # Layer 3: NVN2 hooking, 2D UI & 3D world overlays
│   ├── nvn_types.hpp             # Opaque NVN/NVN2 storage types & constants
│   ├── nvn_hook.hpp / .cpp       # Bootstrap/GetProcAddress hook, swapchain tracking, fences, present hook
│   ├── scene_depth.hpp / .cpp    # Capturing the game's scene depth buffer for occluded 3D overlays
│   ├── ui_shader.hpp / .cpp      # Loading Layout2 MergeShader from RomFS
│   ├── gpu_ui.hpp / .cpp         # GPU quad/glyph/image batch renderer (atlas, descriptors, command lists)
│   ├── cpu_ui.hpp / .cpp         # Text cell grid + 8x8 Press Start 2P fallback & log renderer
│   ├── font_bitmap.hpp / .cpp    # Embedded Press Start 2P glyph table
│   ├── game_font.hpp / .cpp      # RomFS Clarimo UD PE / button glyph rasterizer (stb_truetype)
│   ├── game_image.hpp / .cpp     # Controller & item icon loader (RomFS -> ASTC -> GPU texture)
│   ├── native_ui.hpp / .cpp      # Game-styled panel layout & drawing (shared with host nativepreview)
│   └── overlay3d.hpp / .cpp      # Unified 3D -> 2D/GPU primitive batcher (lines, quads, rings, beams, bars)
│
├── app/                          # Layer 4: Practice-ROM shell & bolt-on extension framework
│   ├── feature.hpp               # Feature base/descriptor & static FeatureRegistry
│   ├── runtime.hpp / .cpp        # ootgz_module_init, frame hook entry, frame advance, dispatch loop
│   ├── job_queue.hpp / .cpp      # One-step-per-frame deferred job queue
│   ├── binds.hpp / .cpp          # Command enum, chord state machine, rebinding
│   ├── ui/                       # Declarative menu framework (replaces menu.c + monolithic menus.c)
│   │   ├── menu.hpp / .cpp       # Menu widget model, navigation, scrolling, editing, squeeze/grid layout
│   │   ├── builder.hpp           # Fluent/lambda MenuBuilder (toggle, int_field, enum_field, action, submenu)
│   │   └── osk.hpp / .cpp        # On-screen keyboard (gz grid + swkbd bridge)
│   ├── settings.hpp / .cpp       # INI load/save registry (features register their own keys!)
│   ├── lang.hpp / .cpp           # Translation lookup table (sd:/sloperinaGZ/lang/)
│   └── remote.hpp / .cpp         # File-driven script runner + per-feature command router
│
├── features/                     # Layer 5: Self-contained bolt-on features
│   ├── registry.cpp              # Single list of enabled Feature instances (easy to toggle for MVP!)
│   ├── link/
│   │   ├── cheats.hpp / .cpp     # Infinite HP/MP/rupees/ammo, 2x speed, mute BGM
│   │   ├── link_menu.hpp / .cpp  # Health, hearts, rupees, equips, inventory & collection menus
│   │   ├── age.hpp / .cpp        # Age override & scene reload
│   │   ├── position.hpp / .cpp   # Save/load position + coordinate editor
│   │   ├── lock.hpp / .cpp       # Axis locks (X/Y/Z) & no-void patch bits
│   │   ├── levitate.hpp / .cpp   # Levitation, hover, CCT no-hit & fall protection
│   │   ├── hsstore.hpp / .cpp    # Hookshot storage watch & force trigger (1.0.0)
│   │   ├── ragdoll.hpp / .cpp    # On-demand ragdoll trigger
│   │   ├── tpose.hpp / .cpp      # Ocarina-breath T-pose lock
│   │   ├── lank.hpp / .cpp       # Lank / Lonk animation-pack patch
│   │   ├── remake.hpp / .cpp     # Rebuild Link actor on demand
│   │   └── title.hpp / .cpp      # Return to title screen from any state
│   ├── scene/
│   │   ├── warp.hpp / .cpp       # Immediate Dm_SY_BancChangeGo warps & exit-override fallback
│   │   ├── timeofday.hpp / .cpp  # WorldMgr clock view/edit
│   │   ├── eventskip.hpp / .cpp  # Skip active cutscene/dialogue/chest flow
│   │   └── quests.hpp / .cpp     # Story quest stages & tutorial flags
│   ├── saves/
│   │   ├── memfile.hpp / .cpp    # Memfile snapshot engine (split cleanly into sub-files!)
│   │   ├── memfile_szm.cpp       # .szm binary format encode/decode via core/binary.hpp
│   │   ├── memfile_actors.cpp    # Actor, Blackboard, held-actor & Cucco state capture/restore
│   │   └── savebackup.hpp / .cpp # Automatic SD save mirror & named/numbered archives + caption refresh
│   ├── views/
│   │   ├── watches.hpp / .cpp    # Built-in & memory watches, locks, timer, lag counter
│   │   ├── enemyhp.hpp / .cpp    # Floating enemy HP bars
│   │   ├── airwall.hpp / .cpp    # Air wall outlines & containment check
│   │   ├── voidmap.hpp / .cpp    # Voxel ground map & deadly void cells
│   │   ├── hitview.hpp / .cpp    # Havok hitboxes, hurtboxes & shield guard arcs
│   │   ├── interactview.hpp/.cpp # Actor interaction/grab/open radii
│   │   ├── guardview.hpp / .cpp  # Guard vision cones & patrol paths
│   │   ├── drownview.hpp / .cpp  # Drowning animal timers & respawn beams
│   │   ├── trail.hpp / .cpp      # Cucco teleport substep trail hook
│   │   └── markers.hpp / .cpp    # Coordinate markers, rings/beams & markers.txt persistence
│   └── debug/
│       ├── actors_menu.hpp/.cpp  # Nearby actor browser, inspector & spawner
│       ├── placer.hpp / .cpp     # Free-placement actor spawner
│       ├── freecam.hpp / .cpp    # Free camera controller
│       ├── memview.hpp / .cpp    # 64-bit hex/value memory viewer & pointer follower
│       ├── flaglog.hpp / .cpp    # Saved progress flag diff logger
│       ├── frametrace.hpp / .cpp # NVN frame command stream trace
│       ├── physdump.hpp / .cpp   # Havok physics world dump to SD
│       ├── divetest.hpp / .cpp   # Automated water dive depth test
│       └── cuccotest.hpp / .cpp  # Automated Cucco drowning test
│
├── third_party/                  # Unmodified C third-party libs (compiled as C, wrapped in game/render)
│   ├── stb_truetype.h
│   ├── zstd_decompress.c / .h
│   └── zstd_shim.h
│
└── host/                         # Layer 6: Host build/preview utilities
    ├── mkips.cpp                 # IPS32 patch generator (reads game/builds.hpp directly; no awk script!)
    ├── nativepreview.cpp         # PC preview of render/native_ui
    └── gpu_ui_stub.cpp           # Host CPU stand-in for gpu_ui

tests/                            # Real C++23 host unit tests (links core/ + game/ + app/ + features/ directly)
├── fakes/                        # FakeMemory, FakeFileSystem, FakeInput, FakeGameData
├── test_core.cpp                 # BinaryReader/Writer, FixedString, FixedPool, MurmurHash3
├── test_binds.cpp
├── test_sdfs.cpp
├── test_memfile.cpp
├── test_levitate.cpp
├── test_safety.cpp
├── test_remote.cpp
└── ...
```

---

## 3. Specifics of Each Part's Implementation

### 3.1 Layer 0 (`core/`) — Freestanding Foundation
- **`Result<T, E>` (`core/types.hpp`):** Thin alias/wrapper over `std::expected<T, E>` with non-throwing helpers (`try_get()`, `value_or()`, and a tiny `TRY(var, expr)` macro for propagating `MemError`/`FsError` without exceptions).
- **Compile-time field hashing (`core/hash.hpp`):** `consteval u32 murmur3(std::string_view)` computes GameData field hashes at compile time—replacing scattered magic hex `#define F_RUPEES 0xA77921D7u` with `constexpr auto F_RUPEES = murmur3("PlayerStatus.Rupee");` (zero runtime cost, self-documenting, impossible to mistype a hash).
- **Explicit allocators (`core/alloc.hpp`):**
  - `FixedPool<N>` encapsulates the 4 MiB `.bss` pool (from `memfile.c`), reusable by any large transient feature.
  - `GameHeap` wraps `aligned_alloc` / `free` from `main` with RAII `UniqueBuf<Alloc>` (automatic `free` on scope exit, eliminating manual leak paths).
- **Bounds-checked serialization (`core/binary.hpp`):** `BinaryReader` / `BinaryWriter` operate on `std::span<const u8>` / `std::span<u8>` with typed `read<T>()` / `write<T>()` and automatic cursor/EOF checking. Replaces ~700 lines of manual pointer-arithmetic serialization in `.szm` memfiles with concise, overflow-proof codecs.
- **Lock-free render handoff (`core/triple_buffer.hpp`):** A generic `TripleBuffer<T>` template replacing the macro/struct boilerplate in `publish.h` (used by `overlay3d`, `enemyhp`, `watches`, `native_ui`).
- **3D Math (`core/math.hpp`):** Value types `Vec2`, `Vec3`, `Vec4`, `Mat34`, `Mat44` with `constexpr` operators (`+`, `-`, `*`, `dot`, `cross`, `normalize`, `world_to_screen`). Eliminates duplicated ad-hoc vector math across `airwall`, `hitview`, `guardview`, `interactview`, `voidmap`, `freecam`, and `placer`.

### 3.2 Layer 1 (`platform/`) — Horizon OS & Native `nn::` Interop
- **Native `nn::` declarations (`platform/nn_sdk.hpp`):** Instead of hand-mangled `extern` names like `_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci`, declare matching C++ namespaces and signatures (`namespace nn::fs { Result OpenFile(FileHandle*, const char*, int); }`). Because `aarch64-none-elf-g++` and Nintendo's compiler both use the Itanium C++ ABI, symbol names match byte-for-byte—and are verified automatically at link time against `lib/imports.txt`.
- **Typed safe memory (`platform/memory.hpp`):**
  - `SafeMem` caches 4 `svcQueryMemory` regions per frame (exact behavior of current `sys.c`), exposed via `IMemory`.
  - **`GamePtr<T>`** wraps a guest `uintptr_t` and **never** allows raw `*ptr` dereferencing. Reading requires `.read()` -> `Result<T, MemError>` or `.follow<U>(offset)` -> `GamePtr<U>`. A 4-level pointer chain collapses from 15 lines of `if (!sys_mapped(...)) return false;` into a single chained expression.
- **Filesystem (`platform/fs.hpp`):** `IFileSystem` interface implemented by `SdFs` (tries `nn::fs::MountSdCard`, then `MountSdCardForDebug`, then kaiHEN CMIF IPC in `sd_ipc.cpp`, preserving exact current priority). RAII `FileHandle` closes automatically on scope exit.
- **Input & GOT hooking (`platform/got.hpp`, `platform/input.hpp`):** `GotHook` parses `MOD0`/`.dynamic`/`.rela.plt` just like current `got.c`, with typed `hook<Fn>(module, symbol, replacement, &orig)` and explicit chaining checks against main's unbound PLT0 slots.

### 3.3 Layer 2 (`game/`) — Reverse-Engineered Engine Facades & `consteval` Dual-Build Validation
- **Compile-time dual-build validation (`game/build_info.hpp`, `game/builds.hpp`):**
  - `BuildOffsets` is a `constexpr` struct holding every offset per build (`1.0.0`, `1.1.1`), where optional/version-specific fields use `std::optional<u32>` (or `Offset` tagged type) and required fields are `u32`.
  - A `consteval bool validate_build(const BuildOffsets&)` function enforces at **compile time** that no required field is `0` unless explicitly marked absent—completely deleting the `Makefile`'s `awk` field-scraper (`z64hd_fields.h`) and moving the check into both `ootgz.elf` and `host/mkips`!
- **Typed game facades (`game/*.hpp`):**
  - Rather than scattering `#define GD_MGR_FILE_COUNT 0xCC0u` and raw `*(uint32_t*)(addr + 0x470)` across features, each engine subsystem gets a small facade class (`GameData`, `Link`, `Actor`, `Pouch`, `EventMgr`, `PhiveWorld`, `PauseMgr`, `SafetyMgr`, `SavePosMgr`) that:
    - Holds a `GamePtr<...>` or reads the active `BuildOffsets`.
    - Exposes typed C++ methods (`gamedata::get<i32>(hash)`, `gamedata::set(hash, val)`, `actor.pos()`, `actor.life()`, `phive::raycast(...)`).
    - Encapsulates direct C++ member-function calls into `main` via a tiny `call_game<Ret(Args...)>(offset, args...)` helper that computes `main_base + offset` and validates the offset is non-zero before calling.

### 3.4 Layer 3 (`render/`) — NVN2 & Unified 3D/2D Presentation
- **Strict thread separation:** Game-thread code never calls NVN directly. It writes immutable frame snapshots into `TripleBuffer<RenderFrame>` objects (`UiFrame`, `Overlay3DFrame`, `WatchFrame`), and the NVN present hook consumes the latest complete snapshot on the render thread.
- **Unified `Overlay3D` (`render/overlay3d.hpp`):** Currently, `airwall.c`, `voidmap.c`, `hitview.c`, `interactview.c`, `guardview.c`, `drownview.c`, `markers.c`, `trail.c`, `placer.c`, and `enemyhp.c` each duplicate projection/clipping/batching logic or custom `overlayui.c` channels. Under `Overlay3D`, every visualization feature emits typed primitives (`line()`, `quad()`, `ring()`, `beam()`, `box()`, `label()`) into one shared `TripleBuffer<Overlay3DList>` with depth-test flags, which `gpu_ui` (with `scene_depth`) renders in a single unified pass.
- **`NativeUi` portability (`render/native_ui.hpp`):** Renders against an abstract `IUiCanvas` (implemented by `GpuUi` on Switch 2 and `CpuCanvas` in `host/nativepreview.cpp`), keeping PC panel previews working cleanly.

### 3.5 Layer 4 (`app/`) — Extensible Bolt-On Shell & Declarative UI
This is the core of making features cleanly "bolt on":

1. **The `Feature` Extension Contract (`app/feature.hpp`):**
   Every feature implements a lightweight `Feature` interface (no heap allocation—each feature is a `constinit` static object registered in `features/registry.cpp`):
   - `name()` — identifier & menu section
   - `on_init(Context&)` — one-time setup after build detection & patch verification
   - `on_frame(Context&)` — per-frame game-thread tick (cheats, watches, state machines, timers)
   - `on_overlay(Context&, Overlay3D&)` — optional 3D world overlay submission
   - `on_menu(MenuBuilder&)` — registers its own menu items into the appropriate top-level tab (`link`, `warps`, `scene`, `inventory`, `watches`, `saves`, `debug`, `settings`)
   - `on_settings(SettingsVisitor&)` — single bidirectional visitor that handles **both** INI load and INI save for the feature's keys (eliminates load/save drift in `settings.c`!)
   - `on_remote(std::string_view cmd, Args&, RemoteOut&)` — optional remote-control script verb handler (eliminates the 2,400-line central `if/else` chain in `remote.c`!)

2. **Declarative Menu Builder (`app/ui/builder.hpp`):**
   Replaces `menus.c`'s **469 static callback functions** with concise inline builders using non-capturing/small-buffer lambdas and direct bindings:
   - `menu.toggle("Infinite Health", cheats.inf_hp)` — binds directly to a `bool&`
   - `menu.int_field("Rupees", F_RUPEES, 0, 999)` — binds directly to a `GameData` hash
   - `menu.choice("Age", age_getter, age_setter, {"Child", "Adult"})`
   - `menu.action("Reload Scene", [&]{ age.reload(); })`
   - `menu.submenu("Air Walls", [&](MenuBuilder& sub){ ... })`
   Each feature builds its own submenu in its own `.cpp` file, keeping every file under ~300–800 lines instead of a 5,445-line `menus.c`.

3. **Runtime Orchestrator (`app/runtime.hpp`):**
   - `ootgz_module_init`: identifies build (`&nnMain - build.nnmain`), validates IPS patch marker & hook slot, installs GOT hooks (`nvnBootstrapLoader`, `nn::hid::GetNpadStates`), installs frame hook pointer.
   - `ootgz_frame_entry`: clears `SafeMem` cache, updates `NpadInput` & `Binds`, handles frame-advance hold/step loop, ticks `JobQueue`, dispatches `Feature::on_frame` and `Feature::on_overlay`, updates `Menu` + `Remote`, and publishes `TripleBuffer` snapshots to `NvnHook`.

### 3.6 Layer 6 (`host/` & `tests/`) — Host Tools & Real Unit Testing
- **`host/mkips.cpp`:** Includes `game/builds.hpp` and `game/patch_abi.hpp` directly. Because `builds.hpp` validates offsets with `consteval`, `mkips` needs no external `awk` step.
- **Host Unit Tests (`tests/`):** Compiled with host `g++ -std=c++23 -Wall -Wextra -Werror` and linked directly against compiled `.o` files from `core/`, `game/`, `app/`, and `features/` plus `tests/fakes/` (`FakeMemory`, `FakeFileSystem`, `FakeInput`). No `#include "../src/ootgz/*.c"` hacks and no fragile stub-header drift.

---

## 4. Complete Mapping of Current Files to the C++23 Architecture

Every one of the **88 stems in `src/ootgz/`**, **3 files in `src/ootgz/third_party/`**, and **3 files in `src/host/`** is mapped below.

### 4.1 Platform, Runtime & Build Plumbing
| Current File(s) | New Location | Notes / Changes |
|---|---|---|
| `crt0.S` | `src/platform/crt0.S` | Kept as-is (`MOD0`, `__nx_module_runtime`). |
| `sys.c`, `sys.h` | `src/platform/svc.hpp/.cpp`, `log.hpp/.cpp`, `memory.hpp/.cpp` | Split into clean SVC wrappers, logger, and `SafeMem` + `GamePtr<T>`. |
| `got.c`, `got.h` | `src/platform/got.hpp/.cpp` | Typed `GotHook::hook<Fn>()` wrapper. |
| `input.c`, `input.h` | `src/platform/input.hpp/.cpp` + `nn_sdk.hpp` | Uses real `nn::hid` C++ declarations; exposes `IInput`. |
| `sdfs.c`, `sdfs.h`, `sdfs_native.h` | `src/platform/fs.hpp/.cpp` + `nn_sdk.hpp` | Real `nn::fs` decls; `IFileSystem` interface + RAII `FileHandle`. |
| `sd_ipc.c`, `sd_ipc.h` | `src/platform/sd_ipc.hpp/.cpp` | Direct port; isolated behind `SdFs` fallback. |
| `swkbd.c`, `swkbd.h` | `src/platform/swkbd.hpp/.cpp` + `nn_sdk.hpp` | Real `nn::swkbd` declarations. |
| `jump.h` | `src/core/jump.hpp` | Kept strictly for `third_party` C escape hatches. |
| `publish.h` | `src/core/triple_buffer.hpp` | Replaced by generic `TripleBuffer<T>`. |
| `ootgz_version.h` | `src/game/patch_abi.hpp` | Shared between NSO and `host/mkips.cpp`. |
| `z64hd.h` | `src/game/build_info.hpp` + `patch_abi.hpp` | `constexpr BuildOffsets` + `consteval` completeness validator. |
| `z64hd_builds.h` | `src/game/builds.hpp` | `1.0.0` & `1.1.1` `constexpr` offset tables. |
| `host/mkips.c` | `src/host/mkips.cpp` | Reads `game/builds.hpp` directly (deletes `Makefile` `awk` step). |
| `host/nativepreview.c`, `host/gpuui_stub.c` | `src/host/nativepreview.cpp`, `gpu_ui_stub.cpp` | Implements `IUiCanvas` for PC preview. |

### 4.2 Game ABI, Engine Facades & Assets
| Current File(s) | New Location | Notes / Changes |
|---|---|---|
| `gamedata.c`, `gamedata.h` | `src/game/gamedata.hpp/.cpp` | Typed `get<T>` / `set<T>` over `GamePtr`, `consteval murmur3` hashes. |
| `link.c`, `link.h` | `src/game/link.hpp/.cpp` | Typed `Link` actor & status facade. |
| `actors.c` *(no `.h`)* | `src/game/actors.hpp/.cpp` | Proper public header; `ActorMgr` range iterator & `Actor` facade. |
| `pouch.c`, `pouch.h` | `src/game/pouch.hpp/.cpp` | Direct `PouchMgr` calls + `JobQueue`-backed multi-step mutations. |
| `view.c`, `view.h` | `src/game/camera.hpp/.cpp` + `core/math.hpp` | Camera matrices & `world_to_screen` projection. |
| `cct.c`, `cct.h` | `src/game/phive.hpp/.cpp` | Merged into `Phive` facade alongside Havok world & raycasts. |
| `pausemgr.c`, `pausemgr.h` | `src/game/pause_mgr.hpp/.cpp` | Typed `PauseType` enum & `PauseMgr` wrapper. |
| `safety.c`, `safety.h` | `src/game/safety_mgr.hpp/.cpp` | `GameSafetyMgr` facade (testable via `FakeMemory`). |
| `savepos.c`, `savepos.h` | `src/game/save_pos.hpp/.cpp` | `AutoSaveMgr` slots & `safety_search` wrapper. |
| `navstate.c`, `navstate.h` | `src/game/nav_state.hpp/.cpp` | `UIMgr` message window & screen inspection. |
| `gamepatch.c`, `gamepatch.h` | `src/game/game_patch.hpp/.cpp` | Runtime RomFS/pack patching service. |
| `gamefile.c`, `gamefile.h` | `src/game/romfs.hpp/.cpp` | RomFS (`content:`) file loader returning `UniqueBuf`. |
| `zstd.c`, `zstd.h` | `src/game/zstd.hpp/.cpp` | Thin C++ wrapper around `third_party/zstd_decompress.c`. |
| `astc.c`, `astc.h` | `src/game/astc.hpp/.cpp` | ASTC 4x4 decoder into `std::span<u8>`. |
| `data.c/.h`, `flagnames.c/.h`, `actornames.c/.h`, `memfilefields.c/.h` | `src/game/generated/*` | Generated by `tools/gendata.py` & `tools/actornames.py` as `constexpr` tables. |
| `third_party/stb_truetype.h`, `zstd_decompress.c/.h`, `zstd_shim.h` | `src/third_party/*` | Kept as pure C; linked/included behind C++ wrappers. |

### 4.3 Rendering & Presentation
| Current File(s) | New Location | Notes / Changes |
|---|---|---|
| `nvn.c`, `nvn.h`, `nvnapi.h` | `src/render/nvn_hook.hpp/.cpp`, `nvn_types.hpp` | Swapchain/fence/present hook; consumes `TripleBuffer` frames. |
| `scenedepth.c`, `scenedepth.h` | `src/render/scene_depth.hpp/.cpp` | Scene depth capture for `GpuUi` / `Overlay3D`. |
| `uishader.c`, `uishader.h` | `src/render/ui_shader.hpp/.cpp` | Loads Layout2 `MergeShader` from `game/romfs`. |
| `gpuui.c`, `gpuui.h` | `src/render/gpu_ui.hpp/.cpp` | Implements `IUiCanvas` + GPU 3D primitive pass. |
| `gfx.c`, `gfx.h` | `src/render/cpu_ui.hpp/.cpp` | Text cell grid, CPU rasterizer, and log fallback. |
| `font.c`, `font.h` | `src/render/font_bitmap.hpp/.cpp` | `constexpr` Press Start 2P 8x8 glyph bitmap. |
| `gamefont.c`, `gamefont.h` | `src/render/game_font.hpp/.cpp` | Clarimo UD PE + button glyph atlas via `stb_truetype`. |
| `gameimage.c`, `gameimage.h` | `src/render/game_image.hpp/.cpp` | Controller diagrams & item icons. |
| `nativeui.c`, `nativeui.h` | `src/render/native_ui.hpp/.cpp` | Game-styled panel rendering against `IUiCanvas`. |
| `overlayui.c`, `overlayui.h` | `src/render/overlay3d.hpp/.cpp` | Generalized into unified 3D primitive batcher for all views. |

### 4.4 Application Shell & UI
| Current File(s) | New Location | Notes / Changes |
|---|---|---|
| `ootgz.c` | `src/app/runtime.hpp/.cpp` + `src/features/registry.cpp` | Slimmed down: init, frame-advance loop, feature dispatch (no hardcoded feature lists!). |
| `job.c`, `job.h` | `src/app/job_queue.hpp/.cpp` | Typed one-step-per-frame `JobQueue`. |
| `binds.c`, `binds.h` | `src/app/binds.hpp/.cpp` | Chord state machine & rebinding (`std::array` + `BitFlags`). |
| `menu.c`, `menu.h` | `src/app/ui/menu.hpp/.cpp` + `builder.hpp` | Widget model + fluent lambda `MenuBuilder`. |
| `menus.c`, `menus.h` | **Dissolved** into each `features/*` `on_menu()` + `features/link/link_menu.cpp` | Eliminates the 5,445-line monolith & 469 static callbacks! |
| `osk.c`, `osk.h` | `src/app/ui/osk.hpp/.cpp` | On-screen keyboard + `swkbd` integration. |
| `settings.c`, `settings.h` | `src/app/settings.hpp/.cpp` + `core/text_formats.hpp` | Visitor-based INI load/save; features own their own keys. |
| `lang.c`, `lang.h` | `src/app/lang.hpp/.cpp` + `core/text_formats.hpp` | Translation lookup using `MiniJsonReader`. |
| `remote.c`, `remote.h` | `src/app/remote.hpp/.cpp` | Core script engine (`wait`, `repeat`, `input`, `status`); feature verbs routed via `Feature::on_remote()`. |

### 4.5 Bolt-On Features (`src/features/`)
| Current File(s) | New Location | Category / Notes |
|---|---|---|
| `cheats.c`, `cheats.h` | `src/features/link/cheats.hpp/.cpp` | Bolt-on `Feature` (HP/MP/rupees/ammo/2x speed/mute BGM). |
| `age.c`, `age.h` | `src/features/link/age.hpp/.cpp` | Age override & scene reload. |
| `position.c`, `position.h` | `src/features/link/position.hpp/.cpp` | Save/load pos & XYZ editor. |
| `lock.c`, `lock.h` | `src/features/link/lock.hpp/.cpp` | Axis locks & no-void patch bits (`game/patch_abi.hpp`). |
| `levitate.c`, `levitate.h` | `src/features/link/levitate.hpp/.cpp` | Uses `game/phive` CCT & `core/state_machine`. |
| `hsstore.c`, `hsstore.h` | `src/features/link/hsstore.hpp/.cpp` | Auto-hidden when `BuildOffsets::hs_hit_vt` is `nullopt`. |
| `ragdoll.c`, `ragdoll.h` | `src/features/link/ragdoll.hpp/.cpp` | Bolt-on `Feature`. |
| `tpose.c`, `tpose.h` | `src/features/link/tpose.hpp/.cpp` | Bolt-on `Feature`. |
| `lank.c`, `lank.h` | `src/features/link/lank.hpp/.cpp` | Built on `game/game_patch`. |
| `remake.c`, `remake.h` | `src/features/link/remake.hpp/.cpp` | Bolt-on `Feature`. |
| `title.c`, `title.h` | `src/features/link/title.hpp/.cpp` | Bolt-on `Feature`. |
| `warp.c`, `warp.h` | `src/features/scene/warp.hpp/.cpp` | Uses `game/events` & `std::variant` warp state machine. |
| `timeofday.c`, `timeofday.h` | `src/features/scene/timeofday.hpp/.cpp` | Bolt-on `Feature`. |
| `eventskip.c`, `eventskip.h` | `src/features/scene/eventskip.hpp/.cpp` | Uses `game/events`. |
| `quests.c`, `quests.h` | `src/features/scene/quests.hpp/.cpp` | Uses `game/gamedata` & `generated/data`. |
| `memfile.c`, `memfile.h` | `src/features/saves/memfile.hpp/.cpp`, `memfile_szm.cpp`, `memfile_actors.cpp` | Split cleanly into orchestration (`std::variant` state machine), `.szm` codec (`core/binary`), and actor/Cucco capture; backed by `FixedPool<4 MiB>`. |
| `savebackup.c`, `savebackup.h` | `src/features/saves/savebackup.hpp/.cpp` | Uses `platform/fs` & `game/nav_state` caption refresh. |
| `watches.c`, `watches.h` | `src/features/views/watches.hpp/.cpp` | Built-in/memory watches & value locks. |
| `enemyhp.c`, `enemyhp.h` | `src/features/views/enemyhp.hpp/.cpp` | Emits bars via `Overlay3D`. |
| `airwall.c`, `airwall.h` | `src/features/views/airwall.hpp/.cpp` | Emits outlines via `Overlay3D`. |
| `voidmap.c`, `voidmap.h` | `src/features/views/voidmap.hpp/.cpp` | Uses `game/phive` raycasts + `Overlay3D`. |
| `hitview.c`, `hitview.h` | `src/features/views/hitview.hpp/.cpp` | Uses `game/phive` Havok shapes + `Overlay3D`. |
| `interactview.c`, `interactview.h` | `src/features/views/interactview.hpp/.cpp` | Uses `game/actors` + `Overlay3D`. |
| `guardview.c`, `guardview.h` | `src/features/views/guardview.hpp/.cpp` | Uses `game/actors` + `Overlay3D`. |
| `drownview.c`, `drownview.h` | `src/features/views/drownview.hpp/.cpp` | Uses `game/actors` + `Overlay3D`. |
| `trail.c`, `trail.h` | `src/features/views/trail.hpp/.cpp` | Substep hook + `Overlay3D`. |
| `markers.c`, `markers.h`, `markerfile.c` | `src/features/views/markers.hpp/.cpp` | `markerfile.c` folds cleanly into `markers.cpp` because `IFileSystem` makes it host-testable directly! |
| `actorsmenu.c`, `actorsmenu.h` | `src/features/debug/actors_menu.hpp/.cpp` | Uses `game/actors` + `MenuBuilder`. |
| `placer.c`, `placer.h` | `src/features/debug/placer.hpp/.cpp` | Uses `game/actors`, `freecam` + `Overlay3D`. |
| `freecam.c`, `freecam.h` | `src/features/debug/freecam.hpp/.cpp` | Uses `game/camera` + `IInput`. |
| `memview.c`, `memview.h` | `src/features/debug/memview.hpp/.cpp` | Uses `SafeMem` + `MenuBuilder`. |
| `flaglog.c`, `flaglog.h` | `src/features/debug/flaglog.hpp/.cpp` | Uses `game/gamedata` + `generated/flagnames`. |
| `frametrace.c`, `frametrace.h` | `src/features/debug/frametrace.hpp/.cpp` | Hooks `render/nvn_hook` trace callback. |
| `physdump.c`, `physdump.h` | `src/features/debug/physdump.hpp/.cpp` | Uses `game/phive` + `platform/fs`. |
| `divetest.c`, `divetest.h` | `src/features/debug/divetest.hpp/.cpp` | Bolt-on debug test `Feature`. |
| `cuccotest.c`, `cuccotest.h` | `src/features/debug/cuccotest.hpp/.cpp` | Bolt-on debug test `Feature`. |

*(All 88 stems in `src/ootgz/`, 3 `third_party/` files, and 3 `src/host/` files are accounted for.)*

---

## 5. Staged MVP & Port Plan (One Commit per Test Checkpoint)

Every stage below lands as **one clean, self-contained commit on `cpp_eh`**, placed at a concrete test boundary (host unit tests, `./docker-make` static checks, and/or live Lichii verification). Nothing advances to the next stage until the current stage's test checkpoint is green.

### Stage 0 — Architectural Baseline *(Commit 0)*
- **Scope:** Commit `docs/ARCHITECTURE.md` before modifying any source or build files.
- **Test checkpoint:** Architecture, file mapping, and commit boundaries reviewed and approved.

### Stage 1 — Wholesale Layout Cutover, `core/`, `consteval` Builds & `host/mkips` *(Commit 1)*
- **Scope:**
  - Wholesale replace `src/ootgz/` with the new `src/` directory layout and update `Makefile` for freestanding C++23 (`aarch64-none-elf-g++ 15.2.0`), adding an automated `.init_array`-empty check alongside the existing `lib/imports.txt` check.
  - Implement `src/core/` essentials (`types.hpp`, `math.hpp`, `string.hpp`, `containers.hpp`, `alloc.hpp`, `binary.hpp`, `text_formats.hpp`, `hash.hpp`, `triple_buffer.hpp`, `state_machine.hpp`).
  - Implement `src/game/{patch_abi.hpp,build_info.hpp,builds.hpp}` with `consteval` dual-build completeness validation and `src/host/mkips.cpp` (removing the `Makefile` `awk` field-scraper).
  - Add host unit test runner + `tests/test_core.cpp` (validating `MurmurHash3` against known GameData hashes, `BinaryReader`/`BinaryWriter`, `FixedPool`, `TripleBuffer`, `FixedString`).
- **Test checkpoint:**
  - `host/mkips` produces **byte-identical** `.ips` patches for both `1.0.0` and `1.1.1` vs. the C baseline.
  - `tests/test_core.cpp` compiles cleanly under host `g++ -std=c++23 -Wall -Wextra -Werror` and passes.

### Stage 2 — Booting Freestanding C++23 NSO (`platform/` + Minimal `app/runtime`) *(Commit 2)*
- **Scope:**
  - Implement `src/platform/`: `crt0.S`, `runtime.cpp`, `svc`, `log`, `memory` (`IMemory`, `SafeMem`, `GamePtr<T>`), `got`, `nn_sdk.hpp` (real C++ `nn::` declarations), `libc_imports.hpp`, and `input` (`IInput`, `NpadInput`).
  - Implement minimal `src/app/runtime.hpp/.cpp` (`ootgz_module_init`, build detection via `&nnMain - build.nnmain`, IPS marker/slot validation, GOT hooks, and per-frame entry point).
  - Expand `lib/imports.txt` with verified ABI-safe `sdk` pure libc functions (`strcmp`, `strncmp`, `memcmp`, `strtol`, etc.) if used.
  - Add `tests/fakes/fake_memory.hpp` + `tests/test_memory.cpp`.
- **Test checkpoint:**
  - `./docker-make` builds `bin/subsdk9` with zero warnings, empty `.init_array`, and passing `lib/imports.txt` check.
  - Host `test_memory` passes.
  - **Live Lichii test:** Game boots with `subsdk9`, emulator log confirms `sloperinaGZ: frame hook installed` and `sloperinaGZ: running on 1.1.1` with no crash during gameplay.

### Stage 3 — CPU On-Screen Renderer, SD Filesystem & Interactive Menu Shell *(Commit 3)*
- **Scope:**
  - Implement `src/platform/{fs,sd_ipc}` (`IFileSystem`, `SdFs` native + debug + kaiHEN fallback).
  - Implement `src/render/{nvn_types,nvn_hook,font_bitmap,cpu_ui}` (swapchain tracking, fences, Press Start 2P 8x8 bitmap rendering straight to the swapchain — fastest verified path to on-screen UI).
  - Implement `src/app/{feature,binds,job_queue,settings}` and `src/app/ui/{menu,builder}` (declarative lambda `MenuBuilder` + input masking while open + frame advance).
  - Add `tests/fakes/fake_fs.hpp`, `tests/fakes/fake_input.hpp`, `tests/test_binds.cpp`, `tests/test_sdfs.cpp`, `tests/test_settings.cpp`.
- **Test checkpoint:**
  - `./docker-make` + all host tests (`test_core`, `test_memory`, `test_binds`, `test_sdfs`, `test_settings`) pass.
  - **Live Lichii test:** `R + R3` opens the on-screen menu, D-pad/L navigates, game ignores masked inputs while menu is open, frame advance pauses/steps, and `sd:/sloperinaGZ/settings.ini` loads/saves cleanly.

### Stage 4 — Game Facades, Vertical-Slice Bolt-On Features & Remote Control *(Commit 4 — MVP Complete)*
- **Scope:**
  - Implement `src/game/{gamedata,link,events}` and `src/game/generated/data.{hpp,cpp}` (update `tools/gendata.py` as needed for C++23 `constexpr` output).
  - Implement `src/app/remote.hpp/.cpp` (script runner + `Feature::on_remote()` routing).
  - Implement `src/features/registry.cpp` and **3 vertical-slice bolt-on features** proving every extension point (`on_frame`, `on_menu`, `on_settings`, `on_remote`, `TripleBuffer` HUD handoff):
    1. `src/features/link/cheats`
    2. `src/features/views/watches` (core built-in + memory watches + HUD overlay)
    3. `src/features/scene/warp` (multi-frame `std::variant` state machine + `Dm_SY_BancChangeGo`)
  - Add `tests/test_gamedata.cpp` and `tests/test_remote.cpp`.
- **Test checkpoint (MVP Sign-Off):**
  - `./docker-make` + full host test suite pass.
  - **Live Lichii test** (via `tools/remote.py` / debug server): toggles cheats, verifies HUD watches update live, executes an immediate warp, and verifies remote control scripts execute end-to-end.

### Stage 5 — GPU Native UI & Unified `Overlay3D` *(Commit 5)*
- **Scope:**
  - Port `src/third_party/`, `src/game/{romfs,zstd,astc}`, `src/render/{ui_shader,scene_depth,gpu_ui,game_font,game_image,native_ui,overlay3d}`, and `src/host/{nativepreview,gpu_ui_stub}`.
  - Add host swapchain format test (`tests/test_render_format.cpp`).
- **Test checkpoint:**
  - `make nativepreview` renders panels on host; host `test_render_format` passes.
  - **Live Lichii test:** Game-styled GPU panels and depth-tested `Overlay3D` primitives render cleanly with no NVN errors or flicker.

### Stages 6–9 — Post-MVP Feature Bolt-Ons *(1 Commit per Feature Group)*
Each group plugs into `src/features/registry.cpp` without modifying `app/runtime` or other features:
- **Stage 6 (Core Link, Inventory & UX):** `game/{pouch,phive}`, `app/{lang,ui/osk}`, `platform/swkbd`, `features/link/{link_menu,age,position,lock,levitate}`, `features/scene/{quests,timeofday,eventskip}`.
  - *Checkpoint:* Host tests (`test_levitate`, `test_cct`) + Lichii inventory/levitate/age check.
- **Stage 7 (Saves & Memfiles):** `game/{actors,save_pos,nav_state,generated/memfilefields}`, `features/saves/{memfile,memfile_szm,memfile_actors,savebackup}`.
  - *Checkpoint:* Full host tests (`test_memfile`, `test_save_caption_reload`) + Lichii save/fast-reload/full-reload/Cucco-memfile check.
- **Stage 8 (3D World Views):** `game/camera`, `features/views/{enemyhp,airwall,voidmap,hitview,interactview,guardview,drownview,trail,markers}`.
  - *Checkpoint:* Host `test_markers` + Lichii 3D overlay check across views.
- **Stage 9 (Debug & Remaining Features + Dual-Build Sign-Off):** `game/{pause_mgr,safety_mgr,game_patch,generated/{flagnames,actornames}}`, `features/debug/*`, `features/link/{hsstore,ragdoll,tpose,lank,remake,title}`.
  - *Checkpoint:* Host tests (`test_safety`, `test_gamepatch`) + Lichii smoke test on both `1.0.0` and `1.1.1`.


---

## 6. Implementation Notes, Gotchas & Improvements Discovered During the Port

The following concrete issues and improvements came up while executing Stages 0–9 and Parity 1–10 on `cpp_eh` and should be kept in mind for future maintenance:

### 6.1 Freestanding C++23 Runtime & Linker Contract
- **Deleting destructors (`_ZdlPvm` / `_ZdlPv`) & `std::string_view::substr` (`_ZSt24__throw_out_of_range_fmtPKcz`):** Even with `-fno-exceptions -fno-rtti`, virtual destructors on interface base classes (`IMemory`, `IInput`, `IFileSystem`, `Feature`, `IUiCanvas`) emit deleting destructors that reference `operator delete(void*)` / `operator delete(void*, size_t)`, and `std::string_view::substr()` pulls in `std::__throw_out_of_range_fmt`. Providing trap implementations in `src/platform/runtime.cpp` satisfies the linker cleanly while keeping `lib/imports.txt` minimal.
- **GCC 13 host vs GCC 15 cross-compiler:** Host WSL ships `g++ 13.3.0` while `devkitpro/devkita64` ships `aarch64-none-elf-g++ 15.2.0`. Helper lambdas inside `consteval` functions (`validate_build`) must be `constexpr` rather than `consteval` to satisfy GCC 13, and `BitFlags::operator==` needs an explicit `const BitFlags&` parameter for `= default`.
- **Safe `sdk` libc imports:** Both `1.0.0` and `1.1.1` export pure musl symbols (`memchr`, `memcmp`, `atan2f`, `cosf`, `sinf`, `tanf`, `hypotf`, etc.) from `sdk`, which were added to `lib/imports.txt`. Struct/macro-dependent libc APIs (`FILE*`, `stat`, `errno`, `<ctype.h>`) remain strictly forbidden. Also watch out for accidental double-precision math or unlisted libc calls: always pass `f32` to `std::atan2` (so it calls `atan2f`, not `atan2`), use `__builtin_sqrtf()` instead of `sqrtf`, and compare strings with `std::string_view ==` instead of `std::strcmp`.
- **`constinit` + `PoolBuf` + `std::variant` under `-fno-exceptions`:**
  - Any RAII buffer stored inside a `constinit` feature global (such as `PoolBuf<CapacityBytes>` inside `MemfileFeature`) must have a `constexpr` destructor whose non-constexpr `reset()` path is guarded by `if (data_)` so constant initialization succeeds with zero `.init_array`.
  - Keep every alternative inside a `std::variant` state machine trivially copyable/destructible (store owning `PoolBuf`s as sibling members on the feature rather than inside a variant state). Non-trivial `std::variant` states cause GCC under `-fno-exceptions` to emit `valueless_by_exception` -> `abort()` calls inside `std::visit`, which fail the `lib/imports.txt` allowlist check.
- **Container safety traps caught by host tests:**
  - `ScratchArena::alloc()` must align the absolute address `base_ + offset_`, not just `offset_`.
  - `FixedString::assign(view)` calls `clear()` before copying, so passing a slice of itself (`text_.assign(text_.view().substr(...))`) self-aliases and truncates to empty — use `FixedString::pop_back()` (and `FixedVec::pop_back()`) instead.
  - `GamePtr<void>::read`/`write` must template on `U = T` to avoid forming `const void&` during class instantiation.

### 6.2 NVN 2 GPU Native UI & Swapchain Rendering
- **`NVNvertexAttribState` is 4 bytes (not 16) and `NVNvertexStreamState` is 8 bytes:** Allocating `g_attribs[2][16]` caused attribute 0 (`_p0` position) to work while attribute 1 (`_u0` texture UV) read zeros from bytes `4..7`, making solid `MergeShader` quads render while textured glyph quads rendered invisibly. Using `alignas(16) u8 g_attribs[2][4]` and `alignas(16) u8 g_streams[1][8]` fixed textured glyph rendering immediately.
- **Texture upload & descriptor barriers:** Uploading newly rasterized `ClarimoUDPE` glyph rows to the `1024x1024` `RG8` atlas requires:
  1. `nvnTextureBuilderSetFlags(&tb, 0)` (block-linear layout).
  2. `nvnCommandBufferSetCopyRowStride(cmd, 0)` (tightly packed staging rows).
  3. `BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR` (`0x40`) once after registering the atlas/sampler descriptors.
  4. `BARRIER_ORDER_PRIMITIVES | BARRIER_ORDER_FRAGMENTS | BARRIER_INVALIDATE_TEXTURE` (`0x13`) after `CopyBufferToTexture`.
  5. Binding `kElementSize` (`0x100`) bytes for VS storage buffer 6 per quad.
- **Capture `g_device` in `hook_getproc` too:** Because `subsdk9` hooks `nvnBootstrapLoader` after `nvnDeviceInitialize` may already have run, capturing `if (dev && !g_device) g_device = dev;` in `hook_getproc` avoids `nvn_failed=1`.
- **Memory & command buffer sizing:** Keep per-slot CPU pixel fallback buffers modest (`0x180000` / 1.5 MiB) so `aligned_alloc` succeeds on the game's constrained heap, while giving command memory `0x40000` (256 KiB) + control memory `0x8000` (32 KiB) so 1,000+ GPU glyph draw calls never exhaust command space.
- **Authentic `master` Native UI look:** Rather than hard-bordered boxes, `src/render/gpu_ui.cpp` uses `MergeShader`'s per-corner vertex colors (`Quad::c[4]`) to reproduce `master`'s smoothstep-feathered warm charcoal `#12100E` `draw_band()` backdrop, `#F5D685` gold title with faded hairline, `#FFF4DC` faded selection band with top/bottom hairlines, warm ivory `#ECE8DE` labels, right-aligned chevrons, and framed toggle checkboxes.

### 6.3 Game Internals & Feature Architecture Improvements
- **Auto-merging `MenuBuilder::submenu()` & 10 canonical root categories:** Making `MenuBuilder::submenu(title, fn)` merge into an existing submenu with the same title on the current page prevents duplicate top-level menus (e.g., multiple features each adding items to `"link"`, `"scene"`, `"save / memfile management"`, or `"debug"`). Pre-registering the 10 canonical `master` root categories (`link`, `warps`, `scene`, `cheats`, `inventory`, `watches`, `save / memfile management`, `debug`, `settings`, `about`) in `app/runtime.cpp` guarantees deterministic top-level ordering while keeping features completely decoupled.
- **Strict layer decoupling via `game::active_env()`, `NvnTraceHooks`, and `Feature` virtual hooks:**
  - All Layer 5 features access guest memory and build offsets exclusively through `game::active_env()` (zero direct `platform::safe_mem()` calls in `src/features/`), and `BuildOffsets` uses `ReqOff`/`OptOff` so missing offsets are a `consteval` compile error for both `1.0.0` and `1.1.1`.
  - Layer 3 (`render/nvn_hook`) exposes `NvnTraceHooks` for `features/debug/frametrace`, and Layer 4 (`app/feature`) exposes optional `on_input(InputArbitrator&)`, `wants_world_freeze()`, `on_frame_end()`, and `on_pause_tick()` hooks — eliminating all reverse `L3 -> L5` and `L4 -> L5` dependencies.
  - `platform::IFileSystem` path joining with Horizon mount prefixes (e.g. `"save:"`) must always insert `'/'` (`"save:/child"`, not `"save:child"`).
  - Monolithic feature buckets (`world_views`, `debug_tools`) were dissolved into single-responsibility bolt-on `Feature`s (37 total registered in `src/features/registry.cpp`), with `SmallAction<24>` powering zero-heap menu callbacks and dynamic `on_enter` pages.
- **Dual remote protocol support:** `src/app/remote.cpp` supports both `tools/remote.py`'s `sd:/sloperinaGZ/remote/cmd.txt` -> `out.txt` (`id <tag>`, `<frame> <tag> <line> ok|err ...`, `<frame> <tag> end`) and direct `sd:/sloperinaGZ/remote_cmd.txt` -> `remote_out.txt`.
- **Generated tables & host test caching:** Generated C tables live in `src/game/generated/` (with `tools/gendata.py` and `tools/actornames.py` updated to emit there directly, and `GD_STR_*` constants in `data.h` to avoid circular header dependencies). Adding `.SECONDARY: $(HOST_LIB_OBJS)` in `Makefile` caches shared host library objects across all feature unit test binaries instead of recompiling them on every `make test`.
