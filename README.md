<div align="center">

<img alt="VISE — VI Script Extender" src="docs/assets/banner.jpg" width="100%">

<br/>

[![Windows CI](https://img.shields.io/github/actions/workflow/status/letilav0/VISE/offline-smoke.yml?branch=main&style=flat-square&label=Windows%20CI&logo=githubactions&logoColor=white)](https://github.com/letilav0/VISE/actions/workflows/offline-smoke.yml)
[![C ABI](https://img.shields.io/badge/C%20ABI-1.0-0ea5e9?style=flat-square)](docs/abi.md)
[![SDK](https://img.shields.io/badge/SDK-C11%20%7C%20C%2B%2B20%20%7C%20Luau-ec4899?style=flat-square)](sdk/include/vise.h)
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

> [!NOTE]
> **Active Development — Offline Foundation & Core Runtime Stack Ready.**
> The public C/C++ SDK (`C ABI 1.0`), standalone offline core, bounded Luau hot-reload plugin, host diagnostics, `vise_core.dll` + `xinput1_4.dll` proxy adapter (with `vise.ini`, steady-clock tick loop, and Luau `scripts/` auto-watch), native/interface dispatch registry, Win32 fiber scheduler, DX12 overlay host + vtable swap-chain hook, runner staging script, and relocatable CMake consumer kit are implemented and verified on Windows x64 (`Debug` & `Release`). Live in-game script-thread hooking and verified `1.0.2.1` runner execution remain separate integration gates.

## Overview

**VISE** (*VI Script Extender*) is an open C/C++ (`.asi`) and Luau modding framework designed for offline single-player GTA VI.

VISE does **not** statically patch the game executable and does **not** bundle a compatibility layer. It is a clean, host-agnostic script loader built around a stable binary interface:

- **Versioned C ABI (`1.0`)** — Size-tagged structs (`vise_host_api_v1`, `vise_plugin_info_v1`), generation-counted opaque handles, explicit status codes, and zero C++ runtime types across module boundaries. Any toolchain that exports a C symbol can build an `.asi`.
- **First-Party Sandboxed Luau Runtime** — `vise-luau.asi` runs against the same public ABI as native plugins, providing `vise.log`, `vise.on_tick`, `WAIT(ms)` / `vise.wait(ms)` coroutines, bounded memory/execution budgets, debounced folder watching, and last-good hot reload on syntax or init errors.
- **Structured Load Diagnostics** — Clear offline host diagnostics distinguish DLL load failures, missing required exports (`vise_plugin_init`), ABI major/minor mismatches, truncated info structs, and invalid metadata views.
- **Data-Driven Build Profiles** — Executable identity and future signatures live in `profiles/*.json` rather than hardcoded C++, keeping plugins insulated from game updates.
- **Shared Renderer-Neutral UI Surface** — Plugins register UI tabs through `register_ui` / `unregister_ui` behind `query_capability("overlay")` instead of hooking `Present` themselves, verified in an independent Windows DirectX 12 fixture.
- **Self-Contained Windows x64 Kit** — CPack builds a compiler-free, statically linked (`KERNEL32.dll` only) distribution with `vise-offline-demo.exe`, `vise-sdk-host.exe`, `vise-luau.asi`, headers, and relocatable `find_package(VISE 0.1)` CMake targets.

---

## Implementation Status

| Component | Status | Verification |
| :--- | :--- | :--- |
| Public C11 ABI & C++20 Header Wrapper (`sdk/`) | **Ready** | C11 x64 layout `_Static_assert`s, relocatable external C11 & C++20 consumer builds |
| Standalone Offline Core & Internals (`core/`) | **Ready** | Tick/UI slots with SEH plugin fault containment, pattern scanner, profile matcher, `vise.ini`, native registry, Win32 fibers |
| First-Party Luau Plugin (`plugins/luau/`) | **Ready** | Luau `0.748`, `WAIT` limits, 1 MiB / 20k safepoints, debounced watch & undo-safe reload |
| Native Plugin Load Diagnostics (`hosts/`) | **Ready** | Missing-export, ABI `2.0`, ABI `1.1`, short-struct, multi-plugin manager & `vise-sdk-host` CTests |
| Windows DX12 Overlay Host, Vtable Hook & Discovery (`core/`, `hosts/dx12-fixture/`) | **Ready** | Real Win32 + DX12 WARP overlay host, live `ResizeBuffers`, `Present` hook, vtable discovery & fixture CTests |
| `xinput1_4.dll` Proxy Adapter & `vise_core.dll` (`adapters/`, `core/`) | **Ready** | `VirtualQuery` mapped-PE boot, `vise.ini`, `natives*.json` loading, tick loop, Luau auto-watch, runner staging & bundle packager |
| Windows x64 Distribution ZIP (`CPack`) | **Ready** | 19-file inventory, PE x64 + SHA-256 checks, `KERNEL32.dll`-only static runtime guard |
| Live In-Game Script Hook & Natives (`ABI 1.1`) | **Next** | Spec & offline `NativeRegistry` ready ([`docs/natives-abi-1.1.md`](docs/natives-abi-1.1.md)); awaits verified live runner gate |

---

## Architecture

```mermaid
flowchart LR
    subgraph Live["Target In-Process Stack (Next Phase)"]
        Runner["runner.exe"] --> Adapter["Adapter (Proxy DLL / Mod Hook)"]
        Adapter --> CoreDLL["core.dll + profiles/*.json"]
    end

    subgraph Offline["Verified Offline Stack (Current)"]
        OfflineHost["Offline Hosts (smoke / demo / sdk-host / dx12-fixture)"] --> OfflineCore["vise::offline_core"]
    end

    CoreDLL -. "C ABI 1.0" .-> NativeASI["plugins/*.asi (C11 / C++20)"]
    CoreDLL -. "C ABI 1.0" .-> LuauASI["vise-luau.asi"]
    OfflineCore -- "C ABI 1.0" --> NativeASI
    OfflineCore -- "C ABI 1.0" --> LuauASI
    LuauASI --> Scripts["scripts/*.luau (Hot-Reload + WAIT)"]
    OfflineCore -- "register_ui" --> DX12["Shared DX12 UI Surface"]
```

For design details, lifetime rules, and thread ownership, see [docs/architecture.md](docs/architecture.md) and [docs/abi.md](docs/abi.md).

---

## Writing a Mod

### Luau Script

Drop a `.luau` file into a watched folder — edits hot-reload on the next debounced tick, and syntax/init errors keep the last working script running:

```lua
local count = 0

vise.on_tick(function(dt)
    count += 1
    vise.log("tick " .. count .. " (dt=" .. dt .. "s)")
    WAIT(1000)
end)
```

### Native C++20 Plugin (`.asi`)

```cpp
#include <vise.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};

void VISE_CALL on_tick(void *, double dt_seconds)
{
    if (dt_seconds > 0.0)
        g_host.log(VISE_LOG_INFO, "example tick");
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
# Configure the full offline suite (core, hosts, diagnostics, Luau, DX12 fixture, packaging)
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DVISE_BUILD_HOSTS=ON `
  -DVISE_BUILD_PLUGINS=ON `
  -DVISE_BUILD_LUAU_TESTS=ON `
  -DVISE_BUILD_LUAU_PLUGIN=ON `
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON

# Build and run all 34 CTests in Debug and Release
cmake --build build --config Debug --parallel 4
ctest --test-dir build -C Debug --output-on-failure --no-tests=error

cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

<details>
<summary><strong>Build Options, Standalone Package, Header-Only SDK Install & Linux</strong></summary>

#### CMake Options

| Option | Default | Description |
| :--- | :---: | :--- |
| `VISE_BUILD_CORE` | `OFF` | Build static `vise::offline_core` library (and `vise::dx12_overlay` on Windows) |
| `VISE_BUILD_HOSTS` | `OFF` | Build offline test hosts, CTest suite, and Windows DX12 fixture |
| `VISE_BUILD_PLUGINS` | `OFF` | Build example native plugins (`hello.asi`) |
| `VISE_BUILD_ADAPTERS` | `OFF` | Build Windows `xinput1_4.dll` proxy adapter and `vise_core.dll` runtime |
| `VISE_BUILD_LUAU_PLUGIN` | `OFF` | Build `vise-luau.asi`, offline CLI hosts, and CPack ZIP config |
| `VISE_BUILD_LUAU_TESTS` | `OFF` | Enable hash-pinned Luau `0.748` offline test suite (requires `VISE_BUILD_HOSTS`) |

#### Package & Verify the Windows x64 Distribution ZIP

```powershell
cpack --config build/CPackConfig.cmake -C Release -B build/dist
./scripts/verify-offline-luau-package.ps1 `
  -Archive build/dist/VISE-Offline-Luau-0.1.0-windows-x64.zip `
  -BuiltPlugin build/plugins/luau/Release/vise-luau.asi `
  -BuiltDemo build/hosts/offline-demo/Release/vise-offline-demo.exe `
  -BuiltSdkHost build/hosts/offline-demo/Release/vise-sdk-host.exe
./scripts/smoke-offline-luau-demo.ps1 -Archive build/dist/VISE-Offline-Luau-0.1.0-windows-x64.zip -ExtractionParent build/dist -VerifyStaticRuntime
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
| [`sdk/`](sdk/) | Public C11 ABI (`vise.h`), header-only C++20 wrapper (`vise.hpp`), CMake package config, external consumer examples |
| [`core/`](core/) | Static `vise::offline_core` (scanners, `vise.ini`, native registry, Win32 fibers, SEH fault guard), `vise::dx12_overlay` (overlay host, vtable hook & discovery), and `vise_core.dll` |
| [`hosts/`](hosts/) | Offline smoke host, core/config/native/fiber/fault-guard/overlay/vtable/discovery/boot CTests, `vise-offline-demo`, `vise-sdk-host`, and standalone DX12 fixture |
| [`plugins/hello-asi/`](plugins/hello-asi/) | Minimal example native `.asi` plugin |
| [`plugins/luau/`](plugins/luau/) | First-party bounded Luau `0.748` plugin, directory watcher, and cooperating host header (`vise_luau.h`) |
| [`profiles/`](profiles/) | Per-build JSON profiles (`1.0.2.1.json`), schema, and example native map catalog (`natives.example.json`) |
| [`adapters/`](adapters/) | Windows `xinput1_4.dll` proxy adapter forwarding to System32 and bootstrapping `vise_core.dll` |
| [`scripts/`](scripts/) | Package inventory, static runtime, demo, external SDK, reversible runner staging & runner bundle (`package-runner-bundle.ps1`) scripts, and example `.luau` mods |
| [`docs/`](docs/) | Architecture, C ABI 1.0/1.1 specs, modding guide, runner integration guide, and offline release checklist |

## Documentation

- [Modding Guide](docs/modding-guide.md) — End-to-end guide for Luau scripts, C++20/C11 `.asi` mods, overlay tabs, `vise.ini`, and load-error troubleshooting
- [Architecture Overview](docs/architecture.md) — Process model, boot sequence, profiles, and overlay design
- [C ABI Specification](docs/abi.md) — Versioning, calling conventions, entry/shutdown contract, handles, and string views
- [Natives & Interface Invocation (`C ABI 1.1`)](docs/natives-abi-1.1.md) — Planned append-only native & typed interface dispatch spec and JSON native map format (with attribution to `reditec` / SparkIV research)
- [Runner Integration Guide](docs/runner-integration.md) — Drop-in `xinput1_4.dll` layout, mapped-PE boot lifecycle, DX12 host notes, and reversible staging with `scripts/stage-victory-test.ps1`
- [Offline Core Contract](core/README.md) — Session ownership, core internals, DX12 overlay host, and `vise_core.dll` runtime
- [Offline Test Hosts & DX12 Fixture](hosts/README.md) — Running CTest, diagnostic fixtures, overlay/vtable tests, and the DX12 window
- [Luau Plugin & Windows Demo Guide](plugins/luau/README.md) — Quickstart, hot-reload semantics, `WAIT` limits, and external SDK builds
- [Offline Release Checklist](docs/offline-release-checklist.md) — Verification steps for Windows x64 candidate packages
- [Contributing Guide](CONTRIBUTING.md) — Local workflow, coding rules, and pull request checklist

---

## Legal & License

VISE is built strictly for **offline, single-player use**. This repository contains no game binaries, assets, dumps, keys, or compatibility layers. You must own a legal copy of the game.

Licensed under the [MIT License](LICENSE).
