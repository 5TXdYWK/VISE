<div align="center">

<img alt="VISE — VI Script Extender" src="docs/assets/banner.jpg" width="100%">

<br/>

[![Windows + Linux CI](https://img.shields.io/github/actions/workflow/status/letilav0/VISE/offline-smoke.yml?branch=main&style=flat-square&label=Windows%20%2B%20Linux%20CI&logo=githubactions&logoColor=white)](https://github.com/letilav0/VISE/actions/workflows/offline-smoke.yml)
[![C ABI](https://img.shields.io/badge/C%20ABI-1.1-0ea5e9?style=flat-square)](docs/abi.md)
[![SDK](https://img.shields.io/badge/SDK-C11%20%7C%20C%2B%2B20%20%7C%20Luau-ec4899?style=flat-square)](sdk/include/vise.h)
[![Verified Natives](https://img.shields.io/badge/1.0.2.1%20Natives-6%2C829%20Audited%20(100%25)-f59e0b?style=flat-square)](docs/ragetools-diff-report.md)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Linux%20x64-6366f1?style=flat-square)](docs/linux-runner-guide.md)
[![License](https://img.shields.io/github/license/letilav0/VISE?style=flat-square&color=10b981)](LICENSE)

<br/>

[Preview](#vise-menu-preview) &nbsp;&middot;&nbsp;
[Overview](#overview) &nbsp;&middot;&nbsp;
[Status](#implementation-status) &nbsp;&middot;&nbsp;
[Architecture](#architecture) &nbsp;&middot;&nbsp;
[Writing a Mod](#writing-a-mod) &nbsp;&middot;&nbsp;
[Building & Testing](#building--testing) &nbsp;&middot;&nbsp;
[Documentation](#documentation) &nbsp;&middot;&nbsp;
[Credits](#credits--legal)

</div>

---

> [!IMPORTANT]
> **Live In-Game Execution Verified (`1.0.2.1`) & Full Cross-Platform CI (`Windows x64` + `Linux x64`).**
> VISE's pure runtime (`vise_core.dll` via `xinput1_4.dll` proxy on Windows, and native `libvise_core.so` + `libvise-luau.so` via `LD_PRELOAD` on Linux x86_64) attaches cleanly to GTA VI `1.0.2.1` (`game_scarlett_master.exe`), hooks the live game script thread (`0x03DE2550`), exposes all **6,829 / 6,829 (100.0%)** binary-audited `1.0.2.1` natives across **58 namespaces** synced with [`ragetools/vi-natives`](https://rage.tools/#/gta6/natives), and runs standalone `.asi` / `.so` plugins and hot-reloadable `.luau` scripts on both Windows and Linux with zero faults. See the [`v0.2.0` Release Notes](docs/releases/v0.2.0.md).

## VISE Menu Preview

Clean-room first-party trainer ([`plugins/vise-menu/`](plugins/vise-menu/), `vise-menu.asi`) built strictly on VISE C ABI `1.1` and **169 binary-verified `1.0.2.1` hashes**, featuring a `GTAVMenuBase`-inspired click-through D3D11 overlay, 5 themes (`Classic Blue`, `Vice Dusk`, `Crimson`, `Emerald`, `Midnight`), Arrow/Numpad navigation, **110 vehicles (14 categories)**, **68 weapons (9 classes)**, **6-DoF Cinematic Freecam**, **Visual FX & Timecycles** (Night/Thermal Vision + 7 verified timecycles), **Population & Traffic density controls**, **Bodyguards & Companions spawner**, **Verified Quick Teleport Presets**, **Ocean Waves Beaufort control**, **Noclip / Invisible / Gravity**, **Speedometer HUD**, and **60s crash-guard config persistence** (`vise-menu.json`):

<table>
  <tr>
    <td align="center" width="49%">
      <img src="docs/assets/vise-menu-preview.png" alt="VISE Menu — Classic Blue Theme" width="100%">
      <br/>
      <sub><strong>Classic Blue</strong> — Default GTA interaction palette</sub>
    </td>
    <td align="center" width="49%">
      <img src="docs/assets/vise-menu-vicedusk.png" alt="VISE Menu — Vice Dusk Theme" width="100%">
      <br/>
      <sub><strong>Vice Dusk</strong> — Neon sunset palette</sub>
    </td>
  </tr>
</table>

---

## Overview

**VISE** (*VI Script Extender*) is an open MIT-licensed C11, C++20 (`.asi` / `.so`), and Luau modding framework engineered for offline single-player GTA VI.

VISE does **not** statically patch the game executable and does **not** bundle a compatibility layer or any game files. The core runtime stays pure and minimal — all trainers, menus, and gameplay mods live strictly as standalone plugins or Luau scripts built against the public C ABI:

- **Native Windows + Linux Core & Luau (`vise_core.dll` / `libvise_core.so` & `libvise-luau.so`)** — Drop-in Windows `xinput1_4.dll` proxy bootstrapping `vise_core.dll` on Windows x64, plus native Linux x86_64 `LD_PRELOAD` core (`adapters/linux_preload/`, `libvise_core.so`) and native `libvise-luau.so` bringing hot-reloadable `.luau` GTA VI mods to Linux (`xmem` / Linux Vesper). Both compile cleanly under `-Werror` and pass all offline + Luau CTests on `ubuntu-latest` CI.
- **Versioned C ABI (`1.1`, backward-compatible with `1.0`)** — Size-tagged structs (`vise_host_api_v1`, `vise_plugin_info_v1`, 32-slot `vise_native_ctx_v1`), 128-byte AVX2-safe native return buffers across Windows & Linux trampolines, generation-counted opaque handles, explicit status codes, lossless 16-byte entity handles & 2-slot `Vec3`s, and zero C++ runtime types across module boundaries.
- **100.0% (6,829 / 6,829) Binary Disassembly Audit & Machine-Importable Patch** — Full [`ragetools/vi-natives`](https://github.com/ragetools/vi-natives) (`rage.tools`) sync across **58/58 namespaces** in [`profiles/natives.1.0.2.1.json`](profiles/natives.1.0.2.1.json), backed by a complete x64 disassembly audit in [`docs/ragetools-diff-report.md`](docs/ragetools-diff-report.md) (**1,051** deduplicated discrepancies, **55** crash/overflow hazards, **11/11** `signature-differs` resolved) and a deterministic machine-importable JSON patch ([`docs/ragetools-pr-patches.json`](docs/ragetools-pr-patches.json)) generated by [`scripts/export-vi-natives-patch.py`](scripts/export-vi-natives-patch.py), plus C++20 constants ([`sdk/include/vise_natives.hpp`](sdk/include/vise_natives.hpp)) and VS Code `luau-lsp` types ([`sdk/luau/vise.d.luau`](sdk/luau/vise.d.luau)).
- **Clean-Room First-Party Trainer (`plugins/vise-menu/`)** — `vise-menu.asi` calls **169 binary-verified `1.0.2.1` hashes** via C ABI `1.1` with a click-through `ImDrawList` D3D11 overlay (`OverlayD3D11`, zero DX12 swap-chain hooking), 5 themes, **110 vehicles (14 categories)**, **68 weapons (9 classes)**, **6-DoF Cinematic Freecam**, **Visual FX & Timecycles** (Night/Thermal Vision + 7 verified timecycles), **Population & Traffic density controls**, **Bodyguards & Companions spawner**, **Verified Quick Teleport Presets**, **Ocean Waves Beaufort control**, **Noclip / Invisible / Gravity**, **Speedometer HUD**, and **60s `config.applying` crash-guard persistence**.
- **Sandboxed Luau Runtime, Helper Library & 7-Mod Starter Pack** — `vise-luau.asi` (Windows) and `libvise-luau.so` (Linux) run Luau `0.748` (`vise.log`, `vise.on_tick`, `WAIT(ms)`, `vise.joaat`, `vise.native.*`, `vise.input.is_key_down`, `vise.ui.*`) with debounced hot reload and bounded execution budgets. Ships with [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) (including bit-for-bit MurmurHash3_x64_128 `model_hash64()`) and **7** showcase Luau mods in [`scripts/examples/`](scripts/examples/) (`freecam.luau`, `chaos_guns.luau`, `world_director.luau`, `vehicle_sandbox.luau`, `ped_companions.luau`, `vise_trainer.luau`, `custom_hud_example.luau`).
- **1-Command Mod Scaffolder & Self-Contained Kits** — Zero-dependency [`scripts/create-vise-mod.ps1`](scripts/create-vise-mod.ps1) (Windows) and [`scripts/create-vise-mod.sh`](scripts/create-vise-mod.sh) (Linux/Bash) generate ready-to-build **C++20**, **C11**, and **Luau** (with VS Code `luau-lsp`) mods in one command, alongside [`examples/cpp-native-mod/`](examples/cpp-native-mod/), an opt-in DX12 Dear ImGui overlay (`enable_overlay = false` default), and `scripts/package-runner-bundle.ps1` runner bundles.

---

## Implementation Status

| Component | Status | Verification |
| :--- | :--- | :--- |
| Public C11 ABI (`1.1`, 32-slot natives) & C++20 SDK (`sdk/`) | **Live & Verified** | C11 x64 `_Static_assert` layout guards, `vise::NativeCall`, 6,829-constant `vise_natives.hpp`, `vise.d.luau` LSP types, ABI 1.0 compatibility |
| Pure Windows Core (`core/` + `adapters/xinput1_4/`) | **Live & Verified** | Script-thread inline detour (`0x03DE2550`), 128B AVX2 return buffer, `.pdata` native verification, mapped-PE scanner, `vise.ini`, Win32 fibers, SEH quarantine, 7-ordinal `xinput1_4.dll` proxy |
| Native Linux Core & Luau (`adapters/linux_preload/`, `plugins/luau/`) | **CI Verified (`ubuntu-latest`)** | `libvise_core.so` & `libvise-luau.so` ELF64 `-Werror` builds & exported symbol checks, `/proc/self/maps` PE64 scanner, `ms_abi` + 128B AVX2 bridge, W^X `mmap` detour, all offline + Luau + `vise.adapter.linux_portability` CTests |
| `1.0.2.1` Audited Native Catalog & Patch Export (`profiles/`, `docs/`) | **100.0% Audited** | **6,829 / 6,829 (100.0%)** binary disassembly audit across **58/58 namespaces** ([`docs/ragetools-diff-report.md`](docs/ragetools-diff-report.md): 1,051 discrepancies, 55 crash/overflow hazards, 11/11 `signature-differs` resolved) + [`docs/ragetools-pr-patches.json`](docs/ragetools-pr-patches.json) via [`scripts/export-vi-natives-patch.py`](scripts/export-vi-natives-patch.py) |
| Clean-Room VISE Menu (`plugins/vise-menu/`) | **Built & Verified** | `vise-menu.asi` (**169** verified `1.0.2.1` hashes, 110 vehicles, 68 weapons, 6-DoF Freecam, Visual FX & 7 timecycles, Population & Traffic, Bodyguards & Companions, Verified Quick Teleport Presets, Ocean Beaufort, Noclip/Invisible/Gravity, Speedometer HUD, 60s crash-guard), `vise.offline.menu_plugin_smoke` & `vise.offline.menu_ui_unit` CTests |
| First-Party Luau Plugin, Helpers & Starter Pack (`plugins/luau/`, `scripts/`) | **Live & Verified** | `vise-luau.asi` (`KERNEL32.dll`-only) & native Linux `libvise-luau.so` (Luau `0.748`), [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) (`model_hash64()`), **7** showcase mods, Windows + Linux Luau CTests |
| 1-Command Mod Scaffolders & C++20 Template (`scripts/`, `examples/`) | **Built & Verified** | [`scripts/create-vise-mod.ps1`](scripts/create-vise-mod.ps1) & [`scripts/create-vise-mod.sh`](scripts/create-vise-mod.sh) generating C++20, C11, and Luau (`luau-lsp`) mods + [`examples/cpp-native-mod/`](examples/cpp-native-mod/) (`/W4 /WX` & `-Werror` clean) |
| Opt-In DX12 Dear ImGui Overlay Host (`core/`) | **Tested (WARP)** | `Present`/`ResizeBuffers`/`ExecuteCommandLists` hooks (`enable_overlay = false` default), headless WARP CTest (`vise.offline.dx12_fixture`) |

---

## Architecture

```mermaid
flowchart LR
    subgraph WinLive["Windows x64 Runtime (Verified on 1.0.2.1)"]
        WinRunner["Windows Runner (ReVIctory / Vesper / VIctory)"] --> Proxy["xinput1_4.dll Proxy"]
        Proxy --> CoreDLL["vise_core.dll + profiles/natives.1.0.2.1.json"]
        CoreDLL -- "x64 Inline Hook (0x03DE2550)" --> ScriptThread["Game Script Thread + 6,829 Verified Natives"]
    end

    subgraph LinuxLive["Linux x64 Runtime (ubuntu-latest CI Verified)"]
        LinuxRunner["Linux Runner (xmem / Linux Vesper)"] -- "LD_PRELOAD" --> CoreSO["libvise_core.so (/proc/self/maps + ms_abi)"]
        CoreSO -- "W^X Inline Hook (0x03DE2550)" --> ScriptThread
    end

    subgraph Offline["Automated Offline Test Suite (Windows + Linux CI)"]
        OfflineHost["Offline Hosts (smoke / demo / sdk-host / dx12-fixture)"] --> OfflineCore["vise::offline_core"]
    end

    CoreDLL -- "C ABI 1.1" --> ViseMenu["vise-menu.asi (D3D11 Click-Through Overlay)"]
    CoreDLL -- "C ABI 1.1" --> NativeMods["plugins/*.asi (C11 / C++20)"]
    CoreSO -- "C ABI 1.1" --> LinuxMods["plugins/*.so (C11 / C++20)"]
    CoreDLL -- "C ABI 1.1" --> LuauASI["vise-luau.asi"]
    CoreSO -- "C ABI 1.1" --> LuauSO["libvise-luau.so"]
    OfflineCore -- "C ABI 1.1" --> NativeMods
    OfflineCore -- "C ABI 1.1" --> LuauASI
    OfflineCore -- "C ABI 1.1" --> LuauSO
    LuauASI --> Scripts["scripts/*.luau (Hot-Reload + vise.native + vise.ui + WAIT)"]
    LuauSO --> Scripts
```

For design details, lifetime rules, and thread ownership, see [docs/architecture.md](docs/architecture.md), [docs/abi.md](docs/abi.md), [docs/natives-abi-1.1.md](docs/natives-abi-1.1.md), and [docs/linux-runner-guide.md](docs/linux-runner-guide.md).

---

## Writing a Mod

### 1-Command Mod Scaffolder (C++20 / C11 / Luau)

Generate a ready-to-build **C++20**, **C11**, or **Luau** (pre-configured with VS Code `luau-lsp` pointing to `sdk/luau/vise.d.luau`) mod in a single command using [`scripts/create-vise-mod.ps1`](scripts/create-vise-mod.ps1) on Windows or [`scripts/create-vise-mod.sh`](scripts/create-vise-mod.sh) on Linux/Bash:

```powershell
# Windows (PowerShell) — supports -Language cpp | c | luau
.\scripts\create-vise-mod.ps1 -Name MyMod -Language cpp -OutDir .\my-mod -Author "YourName"
.\scripts\create-vise-mod.ps1 -Name MyLuauMod -Language luau -OutDir .\my-luau-mod -Author "YourName"
```

```bash
# Linux / Bash — supports --lang cpp | c | luau
./scripts/create-vise-mod.sh --name MyMod --lang cpp --out ./my-mod --author "YourName"
./scripts/create-vise-mod.sh --name MyLuauMod --lang luau --out ./my-luau-mod --author "YourName"
```

### Luau Script (Windows + Native Linux Hot Reload + Helper Library + VS Code LSP)

Drop any `.luau` file into `scripts/` on Windows (`vise-luau.asi`) or Linux (`libvise-luau.so`) — edits hot-reload automatically on the next debounced tick, and syntax or runtime errors stay isolated to that script. Add `"luau-lsp.types.definitionFiles": ["sdk/luau/vise.d.luau"]` to `.vscode/settings.json` for full IntelliSense across `vise.*` and 2,273 high-confidence native names.

Use the reusable helper library [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) (entity/vehicle/world/input helpers + bit-for-bit MurmurHash3_x64_128 `model_hash64()`) and explore all **7** showcase mods in [`scripts/examples/`](scripts/examples/):
- [`freecam.luau`](scripts/examples/freecam.luau) — 6-DoF cinematic camera with roll, FOV zoom, streaming focus, and teleport-to-camera
- [`chaos_guns.luau`](scripts/examples/chaos_guns.luau) — Weapon effects cycler (Teleport / Explosion / Lightning Strike Gun) with live HUD badge
- [`world_director.luau`](scripts/examples/world_director.luau) — Weather, Clock, Slow-Mo, Rain/Wind, Lightning, and City Blackout controller
- [`vehicle_sandbox.luau`](scripts/examples/vehicle_sandbox.luau) — Smooth Nitro Boost, Instant Repair & Wash, Auto-Flip, and pure-Luau Speedometer HUD
- [`ped_companions.luau`](scripts/examples/ped_companions.luau) — Combat Aura, Peacekeeper (Police Ignore / Friendly), Clear Nearby Threats, hostile radar, and Nearest Road Teleport
- [`vise_trainer.luau`](scripts/examples/vise_trainer.luau) — All-in-one hotkey trainer (Godmode, Never Wanted, Infinite Ammo, Waypoint TP, Vehicle Boost, Clock)
- [`custom_hud_example.luau`](scripts/examples/custom_hud_example.luau) — Custom-styled floating `vise.ui.on_menu` window + screen-space telemetry HUD

```lua
local VK_F8 = 0x77
local was_down = false

if not vise.native.available() then
    vise.log("natives unavailable; running offline")
    return
end

vise.on_tick(function()
    local down = vise.input.is_key_down(VK_F8)
    if down and not was_down then
        local ok_h, h = pcall(vise.native.call, "CLOCK::GET_CLOCK_HOURS", "->i32")
        local ok_m, m = pcall(vise.native.call, "CLOCK::GET_CLOCK_MINUTES", "->i32")
        if ok_h and ok_m then
            local next_h = (h + 2) % 24
            pcall(vise.native.call, "CLOCK::SET_CLOCK_TIME", "i32,i32,i32,b->", next_h, m, 0, false)
            vise.log(string.format("Clock -> %02d:%02d", next_h, m))
        end
    end
    was_down = down
end)
```

### Native C++20 Plugin (`.asi` / `.so` with `<vise_natives.hpp>`)

Scaffold with `create-vise-mod` or copy [`examples/cpp-native-mod/`](examples/cpp-native-mod/) to bootstrap a standalone C++20 mod with compile-time access to all 6,829 `1.0.2.1` natives via `<vise_natives.hpp>`:

```cpp
#include <vise.hpp>
#include <vise_natives.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};

void VISE_CALL on_tick(void*, double)
{
    if (!g_host.has_natives())
        return;

    vise::NativeCall call{};
    if (g_host.invoke_native(vise::natives::CLOCK::GET_CLOCK_HOURS, call) == VISE_OK) {
        const int32_t hour = call.return_i32(0);
        (void)hour;
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "example-asi", "0.2.0", "author");
        status != VISE_OK)
        return status;
    if (const auto status = api.register_tick(&on_tick, nullptr, &g_tick);
        status != VISE_OK)
        return status;

    g_host = api;
    g_host.log(VISE_LOG_INFO, "example-asi loaded");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g_host.get() != host)
        return;
    g_host.unregister_tick(g_tick);
    g_host = vise::Host(nullptr);
}
```

<details>
<summary><strong>Pure C11 Plugin Example</strong></summary>

```c
#include <vise.h>
#include <string.h>

static const vise_host_api_v1 *g_host;
static vise_handle_t g_tick;

static vise_str_view_t str_view(const char *s)
{
    const vise_str_view_t v = {s, strlen(s)};
    return v;
}

static void VISE_CALL on_tick(void *user, double dt_seconds)
{
    (void)user;
    if (dt_seconds > 0.0)
        g_host->log(g_host->ctx, VISE_LOG_INFO, str_view("c11 tick"));
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    vise_status_t status;
    if (!vise_host_compatible(host))
        return VISE_ERR_ABI_MISMATCH;
    if (!info || !host->log || !host->register_tick || !host->unregister_tick)
        return VISE_ERR_INVALID_ARG;

    status = host->register_tick(host->ctx, on_tick, NULL, &g_tick);
    if (status != VISE_OK)
        return status;

    *info = (vise_plugin_info_v1){
        sizeof(*info), VISE_ABI_MAJOR, VISE_ABI_MINOR,
        str_view("example-c11"), str_view("0.2.0"), str_view("author")
    };
    g_host = host;
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1 *host)
{
    if (!g_host || host != g_host)
        return;
    host->unregister_tick(host->ctx, g_tick);
    g_host = NULL;
}
```

</details>

---

## Building & Testing

**Windows x64 Requirements:** Visual Studio 2022 (`MSVC 19.44+`), CMake `3.24+`.
**Linux x64 Requirements:** GCC `11+` or Clang `14+` (C++20), CMake `3.24+`.

```powershell
# Windows x64 — Configure the full suite (core, adapters, hosts, vise-menu.asi, Luau, DX12 overlay)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DVISE_BUILD_HOSTS=ON `
  -DVISE_BUILD_PLUGINS=ON `
  -DVISE_BUILD_ADAPTERS=ON `
  -DVISE_BUILD_LUAU_TESTS=ON `
  -DVISE_BUILD_LUAU_PLUGIN=ON `
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON

# Build and run all 40 Windows CTests in Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

```bash
# Linux x64 — Build native libvise_core.so (LD_PRELOAD), libvise-luau.so, offline hosts, and all Linux + Luau CTests
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release \
  -DVISE_BUILD_HOSTS=ON -DVISE_BUILD_PLUGINS=ON -DVISE_BUILD_ADAPTERS=ON \
  -DVISE_BUILD_LUAU_PLUGIN=ON -DVISE_BUILD_LUAU_TESTS=ON \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-linux --parallel 4
ctest --test-dir build-linux --output-on-failure --no-tests=error
```

<details>
<summary><strong>Staging on a Runner, CMake Options, Standalone Packaging & SDK Install</strong></summary>

#### Stage VISE into a Compatible Windows x64 Runner Directory

```powershell
# Manifest-tracked, reversible staging (copies xinput1_4.dll, vise_core.dll, profiles, vise-menu.asi, vise-luau.asi, scripts)
powershell -ExecutionPolicy Bypass -File ./scripts/stage-victory-test.ps1 `
  -StageDir "F:\path\to\runner" -BuildDir build -Config Release -IncludeLuau -IncludeMenu

# Cleanly remove only VISE-staged files
powershell -ExecutionPolicy Bypass -File ./scripts/stage-victory-test.ps1 `
  -StageDir "F:\path\to\runner" -Clean
```

#### CMake Options

| Option | Default | Description |
| :--- | :---: | :--- |
| `VISE_BUILD_CORE` | `OFF` | Build static `vise::offline_core` library (and `vise::dx12_overlay` on Windows) |
| `VISE_BUILD_HOSTS` | `OFF` | Build offline test hosts, CTest suite, and Windows DX12 fixture |
| `VISE_BUILD_PLUGINS` | `OFF` | Build native plugins (`hello.asi` and `vise-menu.asi` on Windows) |
| `VISE_BUILD_MENU_PLUGIN` | `ON` (Win) | Build the clean-room `vise-menu.asi` trainer plugin, unit tests, and preview CLI (requires `VISE_BUILD_PLUGINS`) |
| `VISE_BUILD_ADAPTERS` | `OFF` | Build Windows `xinput1_4.dll` proxy + `vise_core.dll`, or Linux `libvise_core.so` (`LD_PRELOAD`) |
| `VISE_BUILD_LUAU_PLUGIN` | `OFF` | Build `vise-luau.asi` (Windows) or `libvise-luau.so` (Linux), offline CLI hosts, and CPack ZIP config |
| `VISE_BUILD_LUAU_TESTS` | `OFF` | Enable hash-pinned Luau `0.748` offline test suite on Windows & Linux (requires `VISE_BUILD_HOSTS`) |
| `VISE_ENABLE_IMGUI_OVERLAY` | `ON` (Win) | Build Dear ImGui `v1.91.6` opt-in DX12 overlay renderer into `vise::dx12_overlay` |

#### Package & Verify the Windows x64 Distribution ZIPs

```powershell
# Standalone offline Luau + SDK ZIP (KERNEL32.dll-only binaries)
cpack --config build/CPackConfig.cmake -C Release -B build/dist
./scripts/verify-offline-luau-package.ps1 `
  -Archive build/dist/VISE-Offline-Luau-0.1.0-windows-x64.zip `
  -BuiltPlugin build/plugins/luau/Release/vise-luau.asi `
  -BuiltDemo build/hosts/offline-demo/Release/vise-offline-demo.exe `
  -BuiltSdkHost build/hosts/offline-demo/Release/vise-sdk-host.exe

# Drop-in Windows runner bundle ZIP (includes 6,829-native 1.0.2.1 catalog, vise-menu.asi, and Luau starter pack)
powershell -ExecutionPolicy Bypass -File ./scripts/package-runner-bundle.ps1 -BuildDir build -Config Release
```

#### Header-Only SDK Install (`find_package(VISE 0.1 CONFIG REQUIRED)`)

```powershell
cmake -S . -B build/sdk
cmake --install build/sdk --prefix "C:/path/to/VISE-SDK"
```

</details>

---

## Repository Layout

| Path | Purpose |
| :--- | :--- |
| [`sdk/`](sdk/) | Public C11 ABI `1.1` (`vise.h`), C++20 wrapper (`vise.hpp`), 6,829-native catalog (`vise_natives.hpp`), VS Code Luau LSP types (`sdk/luau/vise.d.luau`), CMake package config |
| [`core/`](core/) | Static `vise::offline_core` (scanners, inline hook, 128B AVX2 return buffer, `vise.ini`, native registry, Win32 fibers, SEH fault guard), opt-in `vise::dx12_overlay`, and `vise_core.dll` |
| [`adapters/`](adapters/) | Windows `xinput1_4.dll` proxy adapter (`adapters/xinput1_4/`) and native Linux `LD_PRELOAD` runtime `libvise_core.so` (`adapters/linux_preload/`) |
| [`plugins/vise-menu/`](plugins/vise-menu/) | Clean-room first-party MIT trainer (`vise-menu.asi`) with **169** verified `1.0.2.1` hashes, D3D11 overlay, 5 themes, 110 vehicles, 68 weapons, Freecam, Visual FX, Population, Bodyguards, Quick TP Presets, and unit/smoke tests |
| [`plugins/luau/`](plugins/luau/) | First-party bounded Luau `0.748` plugin (`vise-luau.asi` on Windows, `libvise-luau.so` on Linux: `vise.native`, `vise.ui`, `vise.joaat`, `vise.input`, debounced hot-reload watcher) |
| [`plugins/hello-asi/`](plugins/hello-asi/) | Minimal example native `.asi` plugin |
| [`examples/cpp-native-mod/`](examples/cpp-native-mod/) | Standalone zero-dependency C++20 `.asi` mod template using `<vise.hpp>` and `<vise_natives.hpp>` |
| [`profiles/`](profiles/) | Per-build JSON profiles (`1.0.2.1.json`) and synced 6,829-entry `1.0.2.1` native catalog (`natives.1.0.2.1.json`) |
| [`hosts/`](hosts/) | Offline smoke host, automated CTest suite, `vise-offline-demo`, `vise-sdk-host`, and standalone DX12 fixture |
| [`scripts/`](scripts/) | 1-command mod scaffolders ([`create-vise-mod.ps1`](scripts/create-vise-mod.ps1), [`create-vise-mod.sh`](scripts/create-vise-mod.sh)), `vi-natives` sync (`sync-vi-natives.py`) & JSON patch exporter ([`export-vi-natives-patch.py`](scripts/export-vi-natives-patch.py)), Luau helper lib ([`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau)), and 7-mod starter pack ([`scripts/examples/`](scripts/examples/)) |
| [`docs/`](docs/) | Architecture, C ABI 1.1 specs, Linux `LD_PRELOAD` + Luau guide, `ragetools` sync & 100.0% ABI diff report + JSON patch (`ragetools-pr-patches.json`), modding guide, x64 disassembly shards ([`docs/re-shards/`](docs/re-shards/)), and release notes |

## Documentation

- [Release Notes (`v0.2.0`)](docs/releases/v0.2.0.md) — Headline features, verification metrics, and quickstart install steps
- [Modding Guide](docs/modding-guide.md) — 1-command mod scaffolders (`create-vise-mod.ps1` / `create-vise-mod.sh`), Luau scripts + VS Code `luau-lsp`, C++20 (`vise_natives.hpp`) & C11 `.asi`/`.so` mods, starter pack, `vise.ini`, and troubleshooting
- [VISE Menu (`vise-menu.asi`)](plugins/vise-menu/README.md) — Controls, 5 themes, full menu tree (169 verified hashes, 110 vehicles, 68 weapons, 6-DoF Freecam, Visual FX & 7 timecycles, Population & Traffic, Bodyguards & Companions, Quick TP Presets, Ocean Beaufort, Noclip, Speedometer HUD), and build/test commands
- [GTA VI 1.0.2.1 Master ABI Diff Report (`ragetools/vi-natives`)](docs/ragetools-diff-report.md) — **6,829 / 6,829 (100.0%)** x64 disassembly audit across all 58/58 namespaces cataloging **1,051** deduplicated discrepancies (**55** crash/overflow hazards, 119 64-bit hash fixes, 109 NOOP/const stubs, **11/11** `signature-differs` resolved)
- [Machine-Importable `vi-natives` ABI Patch (`ragetools-pr-patches.json`)](docs/ragetools-pr-patches.json) — Deterministic `vise.vi-natives-abi-audit.v1` JSON patch catalog of all 1,051 verified ABI fixes, generated by [`scripts/export-vi-natives-patch.py`](scripts/export-vi-natives-patch.py)
- [GTA VI Native Catalog Sync (`ragetools/vi-natives`)](docs/ragetools-sync.md) — 6,829 synced `1.0.2.1` natives across 58 namespaces, confidence tiers, `vise_natives.hpp`, `vise.d.luau`, and upstream patch export workflow
- [Linux Compatibility Runner Guide (`LD_PRELOAD`)](docs/linux-runner-guide.md) — Building and running `libvise_core.so` and `libvise-luau.so` on Linux x86_64 (`xmem` / Linux Vesper), hot-reloading `.luau` scripts, and writing Linux `.so` plugins
- [Luau Mod Starter Pack & Helper Library](scripts/examples/README.md) — [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) (`model_hash64()` MurmurHash3_x64_128) + all **7** showcase mods (`freecam.luau`, `chaos_guns.luau`, `world_director.luau`, `vehicle_sandbox.luau`, `ped_companions.luau`, `vise_trainer.luau`, `custom_hud_example.luau`)
- [C++20 Native Mod Template](examples/cpp-native-mod/README.md) — Standalone C++20 `.asi` template with compile-time `vise::natives::*` constants and out-pointer native examples
- [GTA VI 1.0.2.1 Disassembly-Verified Natives](docs/natives-verified-1.0.2.1.md) — Executive summary, exact slot signatures, ABI notes, and index of all 9 deep subsystem disassembly reports in [`docs/re-shards/`](docs/re-shards/)
- [Natives & Interface Invocation (`C ABI 1.1`)](docs/natives-abi-1.1.md) — Append-only native & typed interface dispatch spec and JSON native map format
- [Architecture Overview](docs/architecture.md) — Process model, boot sequence, profiles, script-thread hook, and overlay design
- [C ABI Specification](docs/abi.md) — Versioning, calling conventions, entry/shutdown contract, handles, and string views
- [Runner Integration Guide](docs/runner-integration.md) — Drop-in `xinput1_4.dll` layout, mapped-PE boot lifecycle, DX12 host notes, and reversible staging
- [Offline Core Contract](core/README.md) — Session ownership, core internals, DX12 overlay host, and `vise_core.dll` runtime
- [Offline Test Hosts & DX12 Fixture](hosts/README.md) — Running CTest, diagnostic fixtures, overlay/vtable tests, and the DX12 window
- [Luau Plugin & Windows Demo Guide](plugins/luau/README.md) — Quickstart, hot-reload semantics, `WAIT` limits, and external SDK builds
- [Offline Release Checklist](docs/offline-release-checklist.md) — Verification steps for Windows x64 candidate packages
- [Contributing Guide](CONTRIBUTING.md) — Local workflow, coding rules, and pull request checklist

---

## Credits & Legal

- **reditec** ([SparkIV](https://github.com/reditec/SparkIV) & [OpenRage](https://github.com/reditec/openrage), MIT) — Foundational open-source GTA VI `1.0.2.1` native handler research and RVA tables combined with VISE x64 disassembly verification.
- **ragetools** ([vi-natives](https://github.com/ragetools/vi-natives) & [rage.tools](https://rage.tools/#/gta6/natives)) — Canonical GTA VI native naming alignment, namespaces, and confidence metadata synced across all 6,829 binary-verified `1.0.2.1` handlers.
- **ikt32** ([GTAVMenuBase](https://github.com/ikt32/GTAVMenuBase), MIT) — Classic GTA interaction menu layout proportions and UX inspiration for VISE's clean-room [`vise-menu.asi`](plugins/vise-menu/) renderer.
- **Dear ImGui** ([ocornut/imgui](https://github.com/ocornut/imgui), MIT) and **Luau** ([luau-lang/luau](https://github.com/luau-lang/luau), MIT) — Embedded UI rendering and sandboxed scripting runtimes.
- VISE is built strictly for **offline, single-player use** under the [MIT License](LICENSE). This repository contains no game binaries, assets, dumps, keys, or compatibility layers. You must own a legal copy of the game.
