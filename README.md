<div align="center">

<img alt="VISE — VI Script Extender" src="docs/assets/banner.jpg" width="100%">

<br/>

[![Windows CI](https://img.shields.io/github/actions/workflow/status/letilav0/VISE/offline-smoke.yml?branch=main&style=flat-square&label=Windows%20CI&logo=githubactions&logoColor=white)](https://github.com/letilav0/VISE/actions/workflows/offline-smoke.yml)
[![C ABI](https://img.shields.io/badge/C%20ABI-1.1-0ea5e9?style=flat-square)](docs/abi.md)
[![SDK](https://img.shields.io/badge/SDK-C11%20%7C%20C%2B%2B20%20%7C%20Luau-ec4899?style=flat-square)](sdk/include/vise.h)
[![Verified Natives](https://img.shields.io/badge/1.0.2.1%20Natives-392%20Named%20%7C%206.8k%20Live-f59e0b?style=flat-square)](docs/natives-verified-1.0.2.1.md)
[![Platform](https://img.shields.io/badge/Platform-Windows%20x64-6366f1?style=flat-square)](hosts/README.md)
[![License](https://img.shields.io/github/license/letilav0/VISE?style=flat-square&color=10b981)](LICENSE)

<br/>

[Overview](#overview) &nbsp;&middot;&nbsp;
[Status](#implementation-status) &nbsp;&middot;&nbsp;
[Architecture](#architecture) &nbsp;&middot;&nbsp;
[Writing a Mod](#writing-a-mod) &nbsp;&middot;&nbsp;
[Building & Testing](#building--testing) &nbsp;&middot;&nbsp;
[Documentation](#documentation)

</div>

---

> [!IMPORTANT]
> **Live In-Game Execution Verified (`1.0.2.1`).**
> VISE's drop-in `xinput1_4.dll` -> `vise_core.dll` stack is verified live inside GTA VI `1.0.2.1` (`game_scarlett_master.exe`), hooking the real game script thread (`0x03DE2550`), auto-discovering all **~6,800** live native handlers via `.pdata` alongside **392** named (`324` disassembly-verified) catalog entries, and running both native C++ `.asi` plugins (including the MIT-ported [`gta6master.asi`](plugins/gta6master/)) and hot-reloadable Luau scripts with zero faults.

## Overview

**VISE** (*VI Script Extender*) is an open MIT-licensed C/C++ (`.asi`) and Luau modding framework designed for offline single-player GTA VI.

VISE does **not** statically patch the game executable and does **not** bundle a compatibility layer or any game files. `vise_core.dll` stays a pure, minimal framework runtime — all trainers, menus, and gameplay mods live strictly as standalone `.asi` plugins or `.luau` scripts built against the public ABI:

- **Versioned C ABI (`1.1`, backward-compatible with `1.0`)** — Size-tagged structs (`vise_host_api_v1`, `vise_plugin_info_v1`, `vise_native_ctx_v1` with 32 argument slots), generation-counted opaque handles, explicit status codes, lossless 16-byte entity handles & 2-slot `Vec3`s, and zero C++ runtime types across DLL boundaries. Any toolchain that exports a C symbol can build an `.asi`.
- **Live Script-Thread Hook & ~6,800 Native Bridge** — `vise_core.dll` verifies mapped executable PE pages, attaches a clean-room x64 inline detour to the build's script interpreter tick, discovers every live GTA VI native handler via SEH-guarded `.pdata` scanning alongside canonical names from [`profiles/natives.1.0.2.1.json`](profiles/natives.1.0.2.1.json) (392 named / 324 disassembly-verified in [`docs/natives-verified-1.0.2.1.md`](docs/natives-verified-1.0.2.1.md)), and invokes natives inside SEH fault boundaries on real title script threads.
- **First-Party Sandboxed Luau Runtime** — `vise-luau.asi` runs against the same public ABI as native plugins, providing `vise.log`, `vise.on_tick`, `WAIT(ms)`, `vise.joaat`, `vise.native.*`, `vise.input.is_key_down`, custom `vise.ui.*` HUD/window callbacks, bounded memory/execution budgets, debounced folder watching, and last-good hot reload on syntax or init errors.
- **Standalone Showcase Trainer (`plugins/gta6master.asi`)** — Full MIT-licensed port of **oakboat**'s [gta6master](https://github.com/oakboat/gta6master) running as a standalone VISE ABI 1.1 `.asi` plugin with a separate D3D11 + Dear ImGui overlay window (no invasive DX12 swap-chain hook required) styled in a Classic GTA Interaction Menu / Vice Dusk theme.
- **Optional DX12 Overlay Host** — `vise::dx12_overlay` (`enable_overlay = true` opt-in in `vise.ini`, disabled by default for maximum runner/GPU stability) provides a clean-room Dear ImGui DX12/Win32 renderer verified headless on WARP.
- **Self-Contained Windows x64 Kits** — CPack builds a 19-file, statically linked (`KERNEL32.dll`-only) offline SDK/Luau distribution, and `scripts/package-runner-bundle.ps1` builds a drop-in Windows runner bundle ZIP with SHA-256 verification.

---

## Implementation Status

| Component | Status | Verification |
| :--- | :--- | :--- |
| Public C11 ABI (`1.1`, 32-slot natives) & C++20 Wrapper (`sdk/`) | **Live & Verified** | C11 x64 layout `_Static_assert`s (`vise_host_api_v1`, `vise_native_ctx_v1`), `vise::NativeCall`, ABI 1.0 backward compatibility |
| Pure Core Runtime, SEH Fault Guard & Inline Hook (`core/`) | **Live & Verified** | Script-thread inline detour (`0x03DE2550`), `.pdata` ~6,800 native discovery, executable mapped-PE scanner, `vise.ini`, Win32 fibers, SEH quarantine |
| `1.0.2.1` Verified Native Catalog (`profiles/`) | **Live & Verified** | **392** named (`324` disassembly-verified) entries including `CREATE_VEHICLE` & `GIVE_WEAPON_TO_PED`; live Teleport, Infinite Ammo, Clock & Coords confirmed in-game |
| First-Party Luau Plugin (`plugins/luau/`) | **Live & Verified** | Luau `0.748`, `vise.native.*`, `vise.ui.*`, `vise.joaat`, `vise.input`, `WAIT`, debounced watch & hot reload (`KERNEL32.dll`-only) |
| Standalone `gta6master.asi` Showcase Plugin (`plugins/gta6master/`) | **Built & Smoke-Tested** | MIT port of `oakboat/gta6master` on VISE ABI 1.1 with separate D3D11 ImGui overlay, Vice Dusk / GTA Interaction theme, and offline smoke test |
| `xinput1_4.dll` Proxy Adapter (`adapters/`) | **Live & Verified** | 7-ordinal System32 forwarder, skips runner utility subcommands (`shaders`/`warm`), tested on ReVIctory & Vesper |
| Opt-In DX12 Dear ImGui Overlay Host (`core/`) | **Tested (WARP)** | `Present`/`ResizeBuffers`/`ExecuteCommandLists` hooks (`enable_overlay = false` default), 3-frame headless WARP CTest (`37/37` passing) |

---

## Architecture

```mermaid
flowchart LR
    subgraph Live["Live In-Process Stack (Verified on 1.0.2.1)"]
        Runner["runner.exe (ReVIctory / Vesper / VIctory)"] --> Adapter["xinput1_4.dll Proxy"]
        Adapter --> CoreDLL["vise_core.dll + profiles/1.0.2.1.json + natives.1.0.2.1.json"]
        CoreDLL -- "x64 Inline Hook (0x03DE2550)" --> ScriptThread["Game Script Thread + 347 Verified Natives"]
    end

    subgraph Offline["Verified Offline Test Stack (37/37 CTests)"]
        OfflineHost["Offline Hosts (smoke / demo / sdk-host / dx12-fixture)"] --> OfflineCore["vise::offline_core"]
    end

    CoreDLL -- "C ABI 1.1" --> NativeASI["plugins/*.asi (C11 / C++20)"]
    CoreDLL -- "C ABI 1.1" --> LuauASI["vise-luau.asi"]
    OfflineCore -- "C ABI 1.1" --> NativeASI
    OfflineCore -- "C ABI 1.1" --> LuauASI
    LuauASI --> Scripts["scripts/*.luau (Hot-Reload + vise.native + WAIT)"]
    CoreDLL -- "register_ui" --> DX12["DX12 Dear ImGui Overlay"]
```

For design details, lifetime rules, and thread ownership, see [docs/architecture.md](docs/architecture.md), [docs/abi.md](docs/abi.md), and [docs/natives-abi-1.1.md](docs/natives-abi-1.1.md).

---

## Writing a Mod

### Luau Script (Live GTA VI Natives + Hot Reload)

Drop a `.luau` file into `scripts/` — edits hot-reload automatically on the next debounced tick, and syntax/runtime errors stay contained to that script. See [`scripts/examples/vise_trainer.luau`](scripts/examples/vise_trainer.luau) for a complete multi-hotkey GTA VI trainer (Godmode, Never Wanted, Infinite Ammo, Teleport to Waypoint, Vehicle Boost/Repair, Clock & Slow-Mo):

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

### Native C++20 Plugin (`.asi`)

```cpp
#include <vise.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};
uint64_t g_get_clock_hours = 0;

void VISE_CALL on_tick(void *, double)
{
    if (g_get_clock_hours != 0 && g_host.has_natives()) {
        vise::NativeCall call{};
        if (g_host.invoke_native(g_get_clock_hours, call) == VISE_OK) {
            const int32_t hour = call.return_i32(0);
            (void)hour;
        }
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "example-asi", "0.1.0", "author");
        status != VISE_OK)
        return status;
    if (const auto status = api.register_tick(&on_tick, nullptr, &g_tick);
        status != VISE_OK)
        return status;

    api.resolve_native_name("CLOCK::GET_CLOCK_HOURS", &g_get_clock_hours);
    g_host = api;
    g_host.log(VISE_LOG_INFO, "example-asi loaded");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1 *host)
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
        str_view("example-c11"), str_view("0.1.0"), str_view("author")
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

**Requirements:** Windows x64, Visual Studio 2022 (`MSVC 19.44+`), CMake `3.24+`.

```powershell
# Configure the full suite (core, adapters, hosts, diagnostics, Luau, DX12 ImGui overlay, packaging)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DVISE_BUILD_HOSTS=ON `
  -DVISE_BUILD_PLUGINS=ON `
  -DVISE_BUILD_ADAPTERS=ON `
  -DVISE_BUILD_LUAU_TESTS=ON `
  -DVISE_BUILD_LUAU_PLUGIN=ON `
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON

# Build and run all 37 CTests in Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

<details>
<summary><strong>Staging on a Runner, Build Options, Standalone Package & Linux</strong></summary>

#### Stage VISE into a Compatible Windows x64 Runner Directory

```powershell
# Manifest-tracked, reversible staging (copies xinput1_4.dll, vise_core.dll, profiles, plugins, scripts)
powershell -ExecutionPolicy Bypass -File ./scripts/stage-victory-test.ps1 `
  -StageDir "F:\path\to\runner" -BuildDir build -Config Release -IncludeLuau

# Cleanly remove only VISE-staged files
powershell -ExecutionPolicy Bypass -File ./scripts/stage-victory-test.ps1 `
  -StageDir "F:\path\to\runner" -Clean
```

#### CMake Options

| Option | Default | Description |
| :--- | :---: | :--- |
| `VISE_BUILD_CORE` | `OFF` | Build static `vise::offline_core` library (and `vise::dx12_overlay` on Windows) |
| `VISE_BUILD_HOSTS` | `OFF` | Build offline test hosts, CTest suite, and Windows DX12 fixture |
| `VISE_BUILD_PLUGINS` | `OFF` | Build native plugins (`hello.asi` and `gta6master.asi` on Windows) |
| `VISE_BUILD_GTA6MASTER_PLUGIN` | `ON` (Win) | Build the standalone `gta6master.asi` showcase trainer plugin (requires `VISE_BUILD_PLUGINS`) |
| `VISE_BUILD_ADAPTERS` | `OFF` | Build Windows `xinput1_4.dll` proxy adapter and `vise_core.dll` runtime |
| `VISE_BUILD_LUAU_PLUGIN` | `OFF` | Build `vise-luau.asi`, offline CLI hosts, and CPack ZIP config |
| `VISE_BUILD_LUAU_TESTS` | `OFF` | Enable hash-pinned Luau `0.748` offline test suite (requires `VISE_BUILD_HOSTS`) |
| `VISE_ENABLE_IMGUI_OVERLAY` | `ON` (Win) | Build Dear ImGui `v1.91.6` DX12 overlay renderer into `vise::dx12_overlay` |

#### Package & Verify the Windows x64 Distribution ZIPs

```powershell
# 19-file standalone offline Luau + SDK ZIP (KERNEL32.dll-only binaries)
cpack --config build/CPackConfig.cmake -C Release -B build/dist
./scripts/verify-offline-luau-package.ps1 `
  -Archive build/dist/VISE-Offline-Luau-0.1.0-windows-x64.zip `
  -BuiltPlugin build/plugins/luau/Release/vise-luau.asi `
  -BuiltDemo build/hosts/offline-demo/Release/vise-offline-demo.exe `
  -BuiltSdkHost build/hosts/offline-demo/Release/vise-sdk-host.exe

# Drop-in Windows runner bundle ZIP (includes 1.0.2.1 native map + Luau trainer)
powershell -ExecutionPolicy Bypass -File ./scripts/package-runner-bundle.ps1 -BuildDir build -Config Release
```

#### Header-Only SDK Install (`find_package(VISE 0.1 CONFIG REQUIRED)`)

```powershell
cmake -S . -B build/sdk
cmake --install build/sdk --prefix "C:/path/to/VISE-SDK"
```

#### Linux Offline Core & Smoke Build

```sh
cmake -S . -B build -DVISE_BUILD_HOSTS=ON -DVISE_BUILD_PLUGINS=ON
cmake --build build
ctest --test-dir build --output-on-failure --no-tests=error
```

</details>

---

## Repository Layout

| Path | Purpose |
| :--- | :--- |
| [`sdk/`](sdk/) | Public C11 ABI `1.1` (`vise.h`), header-only C++20 wrapper (`vise.hpp`), CMake package config, external consumer examples |
| [`core/`](core/) | Static `vise::offline_core` (scanners, inline hook, `vise.ini`, native registry, Win32 fibers, SEH fault guard), `vise::dx12_overlay` (DX12 Dear ImGui overlay, vtable hook & discovery), and `vise_core.dll` |
| [`hosts/`](hosts/) | Offline smoke host, 37-test CTest suite, `vise-offline-demo`, `vise-sdk-host`, and standalone DX12 fixture |
| [`plugins/hello-asi/`](plugins/hello-asi/) | Minimal example native `.asi` plugin |
| [`plugins/gta6master/`](plugins/gta6master/) | Standalone MIT port of `oakboat/gta6master` running on VISE ABI 1.1 with separate D3D11 ImGui overlay |
| [`plugins/luau/`](plugins/luau/) | First-party bounded Luau `0.748` plugin (`vise.native`, `vise.ui`, `vise.joaat`, `vise.input`, hot-reload watcher) |
| [`profiles/`](profiles/) | Per-build JSON profiles (`1.0.2.1.json` with `script_tick` hook config) and verified native catalog (`natives.1.0.2.1.json`) |
| [`adapters/`](adapters/) | Windows `xinput1_4.dll` proxy adapter forwarding to System32 and bootstrapping `vise_core.dll` |
| [`scripts/`](scripts/) | Verification, reversible runner staging, runner bundle packager, and example `.luau` mods (`vise_trainer.luau`, `custom_hud_example.luau`) |
| [`licenses/`](licenses/) | Third-party MIT license notices (including [`gta6master-MIT.txt`](licenses/gta6master-MIT.txt)) |
| [`docs/`](docs/) | Architecture, C ABI 1.1 specs, verified 1.0.2.1 native disassembly report, modding guide, and runner integration guide |

## Documentation

- [Modding Guide](docs/modding-guide.md) — End-to-end guide for Luau scripts, C++20/C11 `.asi` mods, `vise.native`, `vise.ini`, and load-error troubleshooting
- [GTA VI 1.0.2.1 Disassembly-Verified Natives](docs/natives-verified-1.0.2.1.md) — 324 disassembly-verified handlers (392 named entries), exact slot signatures, ABI notes, and community corrections
- [GTAVI Master VISE Plugin](plugins/gta6master/README.md) — Standalone `.asi` port of `oakboat/gta6master`, controls, features, and MIT attribution
- [Natives & Interface Invocation (`C ABI 1.1`)](docs/natives-abi-1.1.md) — Implemented append-only native & typed interface dispatch spec and JSON native map format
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

- **oakboat** ([gta6master](https://github.com/oakboat/gta6master), MIT) — Standalone GTA VI trainer features, catalogs, and separate D3D11 overlay architecture ported to VISE ABI 1.1 in [`plugins/gta6master/`](plugins/gta6master/) (full upstream license preserved in [`licenses/gta6master-MIT.txt`](licenses/gta6master-MIT.txt)).
- **reditec** ([SparkIV](https://github.com/reditec/SparkIV) and [OpenRage](https://github.com/reditec/openrage), MIT) — Open-source GTA VI `1.0.2.1` native handler research and initial RVA/name tables combined with VISE x64 handler disassembly verification.
- **Dear ImGui** ([ocornut/imgui](https://github.com/ocornut/imgui), MIT) and **Luau** ([luau-lang/luau](https://github.com/luau-lang/luau), MIT) — Embedded UI and sandboxed scripting runtimes.
- VISE is built strictly for **offline, single-player use** under the [MIT License](LICENSE). This repository contains no game binaries, assets, dumps, keys, or compatibility layers. You must own a legal copy of the game.
