# VISE Roadmap

Engineering roadmap for **VISE** (*VI Script Extender*), targeting **v0.3.0** and subsequent releases.

All milestones below follow VISE's core invariants: offline single-player only, zero static executable patching, pure C11 append-only public ABI (`sdk/include/vise.h`), zero-warning builds (`-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`), and binary-verified GTA VI `1.0.2.1` native evidence.

---

## Current Baseline (`v0.2.0`)

| Area | Verified State |
| :--- | :--- |
| **1.0.2.1 Native Audit** | **6,829 / 6,829 (100.0%)** handlers verified across 58 namespaces (`profiles/natives.1.0.2.1.json`, `0` hash/RVA mismatches), **1,051** deduplicated ABI discrepancies (`docs/ragetools-diff-report.md`, `docs/ragetools-pr-patches.json`), **11 / 11** `signature-differs` resolved, **494** fixed-domain + **357** polymorphic ECS accessors (`docs/architecture/gta6-scarlett-ecs-reference.md`) |
| **Unnamed Native Discovery** | **349** binary-proven `_0x...` handlers (**244 `HIGH`** + **105 `MEDIUM`**) across 15 core modding namespaces out of **2,768** scanned (`docs/re-deep/discovered-unnamed-natives.md`), plus **5** binary contradictions against speculative upstream guesses |
| **Runtime & Fault Isolation** | Windows x64 (`xinput1_4.dll` proxy + `vise_core.dll` + SEH guard) and Linux x64 (`libvise_core.so` `LD_PRELOAD` + `ms_abi` bridge + W^X `mmap` detour + POSIX signal guard) with 128-byte AVX2-safe return buffers and `0x03DE2550` script-thread detour |
| **SDK & Luau Runtime** | C11 ABI `1.1` + header-only C++20 `<vise_game.hpp>` (17+ subsystems), Luau `0.748` (`vise-luau.asi` `KERNEL32.dll`-only / `libvise-luau.so`) with `events`/`storage`/`input`/`native`/`ui`, **20** strict-validated `.luau` scripts (`44` validator unit tests), VS Code Modder Kit (`sdk/vscode/` + `sdk/luau/vise.d.luau` covering 2,328 natives across 22 namespaces) |
| **Trainer & Tooling** | `vise-menu.asi` (D3D11 click-through overlay, 329 vehicles, 106 weapons, 27 Leonida landmarks, 59 verified explosions, safe Path A `Jason <-> Lucia` swap, `1.0.2.1` Mod Shop, Beaufort waves / Flood Leonida, XInput nav, Telemetry HUD, Luau Script Manager), `vise-manage` CLI, GitHub Pages Developer Portal, **48** CTest suites |

---

## `v0.3.0` — Native Upstream Sync, SDK Ergonomics & Cross-Platform Hardening

### 1. Upstream `ragetools/vi-natives` ABI Patching & Unnamed Handler Triage
- **Upstream 1,051 ABI Fixes (`docs/ragetools-pr-patches.json`):** Submit phased PRs to `ragetools/vi-natives` ordered by severity from `vise.vi-natives-abi-audit.v1`:
  1. **Phase 1 — Critical Crash Hazards (45 natives):** 28 multi-cell struct returns (`16B`–`80B`) declared as 1-cell `-> Any` and 17 out-pointer vs. by-value / split-merged 16B handle mismatches.
  2. **Phase 2 — High-Severity ABI & Naming Fixes (192 natives):** 119 64-bit `u64` MurmurHash3/handle width mismatches, 49 AVX2 `ymm` multi-slot struct params, 14 packed 8B `Vector2`/`{u8,u8}` ABIs, 10 unzeroed sub-64-bit / 12B partial returns, and 4 misnamed/misattributed handlers (`_EVICT_IPL_HASH`, `GET_DEADEYE_ABILITY_DEPLETION_DELAY`, `AUDIO::PLAY_SOUND`, `_OVERRIDE_NITROUS_CAPACITY`).
  3. **Phase 3 — Medium Stubs & Cleanup (361 + 453 natives):** 109 NOOP/const stubs, 11/11 `signature-differs` promotions, 10 shared-implementation alias groups (23 natives), skipped/unused parameter slots, and 453 `Any` -> concrete x64 type upgrades.
- **Triage & Promote the 349 Discovered Unnamed Natives:** Review, confirm parameter semantics, and integrate the **244 `HIGH`** and **105 `MEDIUM`** discoveries from `docs/re-deep/discovered-unnamed-natives.md` in namespace batches (`MISC` 60, `PED` 59, `VEHICLE` 50, `TASK` 42, `ENTITY` 29, `AUDIO` 29, `PLAYER` 25, `WEAPON` 16, `GRAPHICS` 14, `CAMERA` 8, `STREAMING` 6, `HUD` 4, `OBJECT` 4, `PHYSICS` 3) into `profiles/natives.1.0.2.1.json`, `<vise_natives.hpp>`, and upstream `vi-natives`.
- **Second-Pass Discovery on Remaining `_0x...` Handlers:** Extend `scripts/discover-unnamed-natives.py` across the remaining **2,419** unverified `_0x...` handlers in the 15 modding namespaces plus high-value secondary namespaces (`INVENTORY`, `LAW`, `MAP`, `INTERIOR`, `PERSCHAR`, `POPULATION`).

### 2. Luau Runtime (`0.748+`) & VS Code Modder Kit
- **Full-Catalog Luau Type Definitions (`sdk/luau/vise.d.luau`):** Expand `sync-vi-natives.py` generation beyond the current 2,328 natives (22 namespaces) to cover all **6,829** verified natives across all **58** namespaces with binary-verified ABI signatures and hazard annotations from `ragetools-pr-patches.json`.
- **Shared Module Loading & Configurable Limits:** Support sandboxed `require()` against `scripts/lib/` (removing the need to copy helpers into single-file scripts) and make the `8`-script / `64 KiB` source / `64 KiB` `vise.storage` limits configurable in `vise.ini` with safe upper bounds.
- **Linux Input Support for `vise.input`:** Replace the no-op Linux `vise.input.is_key_down()` stub with an opt-in, zero-X11-dependency input backend (e.g. `evdev` or runner-bridged key state) so hotkey-driven `.luau` scripts work identically on Linux (`xmem` / SteamOS) and Windows.
- **VS Code Modder Kit Packaging (`sdk/vscode/`):** Add workspace task definitions (`.vscode/tasks.json` templates for `vise-manage validate` and `vise-offline-demo`), schema validation for `vise.ini`, and a one-command installer flag in `vise-manage new-mod` / `create-vise-mod` to copy the kit automatically.

### 3. Cross-Platform Wine/Proton, DXVK & Linux `xmem` Hardening
- **Wine/Proton + DXVK/vkd3d-proton Overlay Verification:** Audit and harden `OverlayD3D11` (click-through `WS_EX_LAYERED | WS_EX_TRANSPARENT`, DWM composition, DPI scaling, and focus handoff) under Wine/Proton + DXVK and Gamescope on SteamOS/Steam Deck.
- **Linux `xmem` / Linux Vesper Live-Runner Matrix:** Validate `libvise_core.so` across `xmem` and Linux Vesper builds, covering split `/proc/self/maps` PE64 segments, `ARCH_GET_GS` vs. `VISE_LINUX_SKIP_TLS_CHECK=1` TLS emulation variants, strict W^X/SELinux `mprotect` fallbacks, and `libvise-luau.so` hot-reload latency.
- **Automated Linux Integration Harness:** Extend `vise.adapter.linux_portability` and CI (`ubuntu-latest`) with synthetic split-mapping, signal-chaining, and `dlopen` fault-quarantine stress tests.

### 4. `vise-menu` Trainer Roadmap
- **Vehicle Paints & Cosmetics Expansion:** Wire verified natives and color/livery/wheel/tint tables from `docs/re-deep/vehicle-paints-cosmetics-1.0.2.1.md` into the `Vehicle -> Mod Parts (1.0.2.1)` submenu.
- **Ped Spawning, Outfits & World Zones:** Expand `Bodyguards & Companions`, ped outfit customization, and zone/pathfind utilities using `docs/re-deep/ped-spawning-population-1.0.2.1.md` and `docs/re-deep/zones-pathfind-scripts-1.0.2.1.md`.
- **Catalog Search & Loadout Presets:** Add incremental text filtering over the **329** vehicles and **106** weapons plus JSON-backed player/vehicle loadout presets under `%LOCALAPPDATA%\VISE\`.
- **Plugin Submenu Registration:** Expose a clean append-only registration path so third-party C++ `.asi` plugins and `.luau` scripts can mount custom toggles/actions inside `vise-menu` without building their own overlay.

---

## `v0.4.0` — C ABI `1.2`, Native Linux Overlay & Multi-Build Readiness

- **Append-Only C ABI `1.2` (`sdk/include/vise.h`):** Maintain strict binary compatibility with ABI `1.1` plugins while evaluating append-only additions for typed event pub/sub across C++/Luau boundaries, structured UI menu registration, and async asset-streaming helpers.
- **Native Linux Menu / Overlay Backend:** Evaluate a lightweight Vulkan/Wayland or runner-hosted `ImDrawList` backend so `libvise-menu.so` and `vise.ui.*` render natively on Linux (`xmem` / SteamOS) without requiring Wine/D3D11.
- **Multi-Build Profile Pipeline (`profiles/*.json`):** Generalize `1.0.2.1.json` pattern/signature descriptors and add an automated profile-diff script to onboard future GTA VI builds (including eventual PC releases) without changing plugin source code.
- **Developer Portal Enhancements (`site/`):** Surface binary-proven unnamed natives, ECS component cross-references (`494` fixed-domain + `357` polymorphic), and ABI hazard badges directly in the searchable native browser.

---

## Non-Goals

To keep VISE focused, maintainable, and legally clean, the following remain **out of scope**:
- **Online / Multiplayer support:** VISE is strictly offline, single-player only.
- **Static executable patching or asset redistribution:** No game binaries, `.rpf` assets, memory dumps, decryption keys, or compatibility layers will ever be committed or bundled.
- **Breaking C ABI `1.x` compatibility:** Existing `.asi`/`.so` plugins compiled against `vise.h` `1.1` must continue to load without recompilation across `1.x` minor updates.

---

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for local build/CTest setup and ABI rules. To propose a milestone or report a native ABI/RE finding, open an issue using the templates in [`.github/ISSUE_TEMPLATE/`](.github/ISSUE_TEMPLATE/).
