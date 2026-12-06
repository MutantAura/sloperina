# Platform Notes

Platform- and host-specific details for running `sloperinaGZ` outside standard Nintendo Switch 2 / emulator environments. (Game-level reverse engineering stays in [FINDINGS.md](FINDINGS.md).)

---

## Longshot PC Recompilation (`1.1.1` / `e0f3ccfa`)

Longshot (`v4.0.0+`) ahead-of-time lifts `exefs/subsdk9` and `exefs/E0F3CCFAF50065AE4EA01EB5AEB13B1A45DA3348.ips` from a profile folder mod (`permissions = ["exefs"]`) into native x86_64 code. A single `subsdk9` binary supports Switch, emulators, and Longshot; only the `.ips` differs (`mkips --longshot`).

### Build & packaging
- **Compiler flags (`Makefile`)**:
  - `-funwind-tables` + `-Wl,--eh-frame-hdr` populates `MOD0`'s `.eh_frame_hdr` so Longshot's CFG lifter discovers every `static` callback function (such as menu item getters/setters) without missing indirect-call targets.
  - `-fno-jump-tables` avoids GCC `ldrh + adr + add + br` switch jump tables that Longshot's Clang jump-table recognizer does not match.
- **Staging**: `./docker-make longshot` outputs `mod.toml`, `exefs/subsdk9`, and `exefs/E0F3CCFAF50065AE4EA01EB5AEB13B1A45DA3348.ips` into `build/longshot/`.
- **Release & installers**: `scripts/make-release.sh` bundles `build/longshot/` as `files/longshot/` inside the release zip; `scripts/install.ps1` and `scripts/install.sh` auto-detect Longshot profiles and install/uninstall `mods/sloperinaGZ/`.

### IPS differences (`mkips --longshot`)
Longshot lowers `main`'s PLT stubs to static direct tail calls, so runtime `got_hook` on `main` never fires. When built with `--longshot`:
- Sets `OOTGZ_FLAG_DIRECT_HOOKS` (`1u`) at `cave_start + 0x10` (`OOTGZ_FLAGS_OFF`).
- Emits 5-instruction code-cave stubs at `cave_start + 0x380` (`OOTGZ_DIRECT_STUBS_OFF`) backed by 8-byte BSS slots past `trail_slot`, and redirects `main`'s `bl` call sites:
  - `nvnBootstrapLoader`: `0x346BF88`, `0x346BF98`, `0x346BFB4` (PLT `0x3C42A90`)
  - `nn::hid::GetNpadStates` (`FullKey`, `Handheld`, `JoyDual`, `JoyLeft`, `JoyRight`): `0x346966C`, `0x3469698`, `0x34694F8`, `0x3469524`, `0x3469550`
  - `nn::fs::Commit`: `0x0DE0438`, `0x0DE0930` (PLT `0x3C429B0`)
- NOPs `main+0x10ADBCC` (`b.ls abort`) so `subsdk9`'s ~24 MB BSS does not trip the game's 137 MB (`0x8900000`) `Program` boot memory-budget assertion.

### Runtime host differences
All Longshot-specific runtime paths are gated on `sys_longshot_host` / `ootgz_direct_slot(...)` so Switch and emulator behavior is unchanged:
- **Storage (`sdfs.c`, `sdfs_native.h`)**: Longshot does not HLE `MountSdCard*` or `sm:` IPC (calling lifted `MountSdCard` triggers `svcBreak` in `sdk`). Under Longshot, `sdfs_mount()` calls weak `nn::fs::CreateCacheStorage(0, 0, 0)` + `nn::fs::MountCacheStorage("ootgz", 0)` first, mapping `ootgz:/sloperinaGZ/` to `%APPDATA%\Longshot\cache\0\sloperinaGZ\` (Windows) or `$XDG_DATA_HOME/Longshot/cache/0/sloperinaGZ/` (Linux).
- **Input (`input.c`)**: Longshot HLEs public `nn::hid::GetNpadStates` (not `nn::hid::detail::GetNpadStates`) and intentionally omits virtual stick-direction bits `16–23`. Under Longshot, `input.c` polls the public imports directly and synthesizes bits `16–23` from `lx/ly/rx/ry` (`±0x4000`).
- **On-screen keyboard (`swkbd.c`)**: `nn::swkbd` is not HLE'd; `swkbd.c` skips it under Longshot and uses `sloperinaGZ`'s built-in `osk.c`.
- **VAMM memory (`sys.c`)**: Longshot allocates `MapPhysicalMemory` / VAMM regions (including VolumeStats octrees read by `voidmap.c`) top-down from `0x8000000000` (496–512 GB), but `hos_svc.c`'s `svcQueryMemory` omits those regions and reports `Free`. Under Longshot, `sys_mapped()` permits non-exec (`!(perm & SYS_PERM_X)`) checks in `0x7000000000..0x8000000000`.
