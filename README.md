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

[Getting Started](docs/getting-started.md) &nbsp;&middot;&nbsp;
[Preview](#vise-menu-preview) &nbsp;&middot;&nbsp;
[Overview](#overview) &nbsp;&middot;&nbsp;
[Status](#implementation-status) &nbsp;&middot;&nbsp;
[Architecture](#architecture) &nbsp;&middot;&nbsp;
[Writing a Mod](#writing-a-mod) &nbsp;&middot;&nbsp;
[Building & Testing](#building--testing) &nbsp;&middot;&nbsp;
[Documentation](#documentation)

</div>

---

> [!IMPORTANT]
> **Live In-Game Execution Verified (`1.0.2.1`) & Full Cross-Platform CI (`Windows x64` + `Linux x64`).**
> VISE's pure runtime (`vise_core.dll` via `xinput1_4.dll` proxy on Windows, and native `libvise_core.so` + `libvise-luau.so` via `LD_PRELOAD` on Linux x86_64) attaches cleanly to GTA VI `1.0.2.1` (`game_scarlett_master.exe`), hooks the live game script thread (`0x03DE2550`), exposes all **6,829 / 6,829 (100.0%)** binary-audited `1.0.2.1` natives across **58 namespaces** — backed by **10** deep binary RE references covering **700+** individually disassembled `1.0.2.1` native implementations, **1,051** ABI diffs cataloged vs community DB, **349** newly discovered binary-proven unnamed natives, and **494** fixed-domain + **68** global ECS component accessors — and runs standalone `.asi` / `.so` plugins and hot-reloadable `.luau` scripts with cross-platform plugin fault isolation. See the [Getting Started Guide](docs/getting-started.md) and [`v0.2.0` Release Notes](docs/releases/v0.2.0.md).

## VISE Menu Preview

Clean-room first-party MIT trainer ([`plugins/vise-menu/`](plugins/vise-menu/), `vise-menu.asi`) built strictly on VISE C ABI `1.1`, featuring a `GTAVMenuBase`-inspired click-through D3D11 overlay (`OverlayD3D11`, zero DX12 swap-chain hooking), 5 themes (`Classic Blue`, `Vice Dusk`, `Crimson`, `Emerald`, `Midnight`), full **Keyboard + Xbox XInput Gamepad navigation** (`RB + D-Pad Left`, `RB + A`, or `LB + D-Pad Left`), **Live Telemetry HUD** (speed, coordinates, heading/compass, `JASON`/`LUCIA` badge), **In-Game Luau Script Manager**, **6-star wanted (`0..6`, Ped-handle ABI)**, real **6-zone body armour**, verified `1.0.2.1` **`ePedScriptConfigFlags`** (`6=Seatbelt`, `51=PreventAutoShuffle`, `209=NoCriticalHits`, `211=NeverDrown`, `540=InfiniteStamina`), **Wallet / Bank / Stash cash**, **329 verified GTA VI vehicles across 25 classes** (+ favorites, normalized `[0..1]` health/dirt, **Infinite Nitrous & Fuel**, and `1.0.2.1` Vehicle Mod Shop), **106 single-weapon acquire/equip keys** across 10 classes (**Longarm Carry Limit `2..50`**, **Explosive Ammo & Fire Ammo** native cheats, **Infinite Ammo / No Reload**, true outgoing **One-Hit Kill**), **27 verified Leonida landmarks & sky overlooks** (`X ∈ [-10156, +4712], Y ∈ [-8574, +10742]`), **59 dual-hash-verified `eExplosionTag` entries**, **safe Path A `Jason <-> Lucia` protagonist switcher**, **Beaufort Ocean Waves (`-1..12`) & Global Water Height Offset (Flood Leonida)**, **Radio/Audio & AnimPostFX**, **6-DoF Cinematic Freecam**, **Population & Traffic controls**, **Bodyguards & Companions**, and **60s crash-guard config persistence** (`vise-menu.json`):

<table>
  <tr>
    <td align="center" width="49%">
      <img src="docs/assets/vise-menu-preview.png" alt="VISE Menu — Classic Blue Theme" width="100%">
      <br/>
      <sub><strong>Classic Blue</strong> — Default GTA interaction palette + Telemetry HUD</sub>
    </td>
    <td align="center" width="49%">
      <img src="docs/assets/vise-menu-vicedusk.png" alt="VISE Menu — Vice Dusk Theme" width="100%">
      <br/>
      <sub><strong>Vice Dusk</strong> — Neon sunset palette + Telemetry HUD</sub>
    </td>
  </tr>
</table>

---

## Overview

**VISE** (*VI Script Extender*) is an open MIT-licensed C11, C++20 (`.asi` / `.so`), and Luau modding framework engineered for offline single-player GTA VI.

VISE does **not** statically patch the game executable and does **not** bundle a compatibility layer or any game files. The core runtime stays pure and minimal — all trainers, menus, and gameplay mods live strictly as standalone plugins or Luau scripts built against the public C ABI:

- **Native Windows + Linux Core with Cross-Platform Fault Isolation (`vise_core.dll` / `libvise_core.so`)** — Drop-in Windows `xinput1_4.dll` proxy bootstrapping `vise_core.dll` on Windows x64, plus native Linux x86_64 `LD_PRELOAD` core (`adapters/linux_preload/`, `libvise_core.so`) and native `libvise-luau.so` for Linux runners (`xmem` / Linux Vesper). Windows SEH and Linux POSIX (`SIGSEGV`/`SIGBUS`/`SIGILL`/`SIGFPE`) fault guards isolate crashing plugins with actionable module+RVA+access-violation crash telemetry without bringing down the game.
- **Versioned C ABI (`1.1`, backward-compatible with `1.0`) & High-Level C++20 SDK (`sdk/`)** — Size-tagged structs (`vise_host_api_v1`, `vise_plugin_info_v1`, 32-slot `vise_native_ctx_v1`), 128-byte AVX2-safe native return buffers across Windows & Linux trampolines, lossless 16-byte entity handles & 2-slot `Vec3`s, compile-time 6,829-native constants (`<vise_natives.hpp>`), and high-level `<vise_game.hpp>` wrappers for `Protagonist`, `Player`, `Ped`, `Entity`, `Vehicle`, `Fire`, `Audio`, `Object`, `Graphics`, `Camera`, `Map`, `Streaming`, `Weapon`, `Inventory`, `Water`, `Clock`, and `World` (plus `Task`), backed by **2** complete C++20 example mods ([`examples/cpp-native-mod/`](examples/cpp-native-mod/) and [`examples/cpp-telemetry-hud/`](examples/cpp-telemetry-hud/)).
- **100.0% (6,829 / 6,829) Binary Disassembly Audit, 10 Deep RE References & ECS Map** — Full [`ragetools/vi-natives`](https://github.com/ragetools/vi-natives) sync across **58/58 namespaces** ([`profiles/natives.1.0.2.1.json`](profiles/natives.1.0.2.1.json)), **10** deep binary RE references in [`docs/re-deep/`](docs/re-deep/) covering **700+** individually disassembled `1.0.2.1` native implementations, **1,051** deduplicated ABI discrepancies ([`docs/ragetools-diff-report.md`](docs/ragetools-diff-report.md) + machine-importable [`docs/ragetools-pr-patches.json`](docs/ragetools-pr-patches.json)), **349** newly discovered binary-proven unnamed natives (**244 `HIGH`** + **105 `MEDIUM`** in [`docs/re-deep/discovered-unnamed-natives.md`](docs/re-deep/discovered-unnamed-natives.md)), and **494** fixed-domain ECS component accessors across **159** unique components + **357** polymorphic accessors across **68** global IDs ([`docs/architecture/gta6-scarlett-ecs-reference.md`](docs/architecture/gta6-scarlett-ecs-reference.md)).
- **Live `vise-menu.asi` Trainer (`plugins/vise-menu/`)** — Click-through D3D11 overlay (`OverlayD3D11`), 5 themes, **6-star wanted (`0..6`, Ped-handle ABI)**, real **6-zone body armour**, verified `1.0.2.1` **`ePedScriptConfigFlags`** (`6`/`51`/`209`/`211`/`540`), **Wallet / Bank / Stash cash**, **329** verified GTA VI vehicles across **25 classes** (normalized `[0..1]` health/dirt, Infinite Nitrous/Fuel, `1.0.2.1` Vehicle Mod Shop), **106** single-weapon acquire/equip keys (Longarm Carry Limit `2..50`, native Explosive & Fire Ammo cheats, Infinite Ammo / No Reload, true outgoing One-Hit Kill), **27** verified Leonida landmarks & sky overlooks, **59** dual-hash-verified `eExplosionTag` entries, safe Path A `Jason <-> Lucia` protagonist switcher, Beaufort Ocean Waves (`-1..12`) & Global Water Height Offset (Flood Leonida), Radio/Audio & AnimPostFX, Xbox XInput gamepad nav, Live Telemetry HUD, In-Game Luau Script Manager, and 60s crash-guard persistence.
- **Sandboxed Luau Runtime, 18 Strict-Validated Scripts & VS Code Modder Kit (`plugins/luau/`, `scripts/`, `sdk/vscode/`)** — `vise-luau.asi` (`KERNEL32.dll`-only static runtime on Windows) and native `libvise-luau.so` (Linux) run Luau `0.748` with `vise.events` (cross-script pub/sub), `vise.storage` (sandboxed per-script JSON KV), `vise.input` (`is_down`/`just_pressed` with friendly key names), `vise.stats()`, `vise.version()`, `vise.platform()`, `vise.native.*`, `vise.ui.*`, `WAIT(ms)`, and debounced hot reload. Ships **18** strict-validated `.luau` scripts (verified via `scripts/validate-luau-scripts.py --strict --check` with **31** unit tests), [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau), and the VS Code Modder Kit ([`sdk/vscode/`](sdk/vscode/) + [`sdk/luau/vise.d.luau`](sdk/luau/vise.d.luau)).
- **Installer CLI, 1-Command Mod Scaffolder & Interactive Developer Portal** — Zero-dependency [`scripts/vise-manage.py`](scripts/vise-manage.py) (`vise-manage.ps1` / `vise-manage.sh`) provides `install`, `doctor`, `plugins`, `scripts`, `new-mod` (`create-vise-mod.{ps1,sh}`), `lookup`, and `validate`, paired with an interactive static GitHub Pages Developer Portal ([`site/`](site/)) indexing all 6,829 natives, assets, and ECS components.

---

## Implementation Status

| Component | Status | Verification |
| :--- | :--- | :--- |
| Public C11 ABI (`1.1`) & C++20 SDK (`sdk/`) | **Live & Verified** | C11 x64 `_Static_assert` layout guards, `<vise_natives.hpp>` (6,829 constants), `<vise_game.hpp>` (`Protagonist`, `Player`, `Ped`, `Entity`, `Vehicle`, `Fire`, `Audio`, `Object`, `Graphics`, `Camera`, `Map`, `Streaming`, `Weapon`, `Inventory`, `Water`, `Clock`, `World`, `Task`), VS Code Modder Kit (`sdk/vscode/` + `sdk/luau/vise.d.luau`) |
| Pure Windows Core (`core/` + `adapters/xinput1_4/`) | **Live & Verified** | Script-thread inline detour (`0x03DE2550`), 128B AVX2 return buffer, `.pdata` native verification, mapped-PE scanner, `vise.ini`, Win32 fibers, Windows SEH plugin fault isolation with module+RVA+AV crash telemetry, 7-ordinal `xinput1_4.dll` proxy |
| Native Linux Core & Luau (`adapters/linux_preload/`, `plugins/luau/`) | **CI Verified (`ubuntu-latest`)** | `libvise_core.so` & `libvise-luau.so` ELF64 `-Werror` builds & exported symbol checks, `/proc/self/maps` PE64 scanner, `ms_abi` + 128B AVX2 bridge, W^X `mmap` detour, Linux POSIX (`SIGSEGV`/`SIGBUS`/`SIGILL`/`SIGFPE`) fault isolation with `dladdr` telemetry, `vise.adapter.linux_portability` |
| `1.0.2.1` Native Audit, 10 Deep RE Docs & ECS Map (`profiles/`, `docs/`) | **100.0% Audited** | **6,829 / 6,829** native audit across 58 namespaces + **10** deep RE references (**700+** individually disassembled native implementations) + **1,051** ABI diffs (`ragetools-diff-report.md`, `ragetools-pr-patches.json`) + **349** binary-proven unnamed natives (244 `HIGH` + 105 `MEDIUM`) + **494** fixed-domain (159 IDs) & **357** polymorphic (68 global IDs) ECS accessors |
| Live `vise-menu.asi` Trainer (`plugins/vise-menu/`) | **Built & Verified** | 6-star wanted, 6-zone body armour, Explosive/Fire Ammo native cheats, Infinite Ammo / No Reload, outgoing One-Hit Kill, Longarm Carry Limit `2..50`, Wallet/Bank/Stash cash, normalized `[0..1]` vehicle health/dirt + Infinite Nitrous/Fuel, Beaufort Ocean Waves & Flood Leonida, verified `ePedScriptConfigFlags`, **329** vehicles (25 classes), **106** weapons, **27** Leonida landmarks, **59** dual-hash-verified explosions, safe Path A swap, Vehicle Mod Shop, Radio/AnimPostFX, XInput gamepad nav, Live Telemetry HUD, Luau Script Manager; `vise.offline.menu_plugin_smoke` & `vise.offline.menu_ui_unit` |
| Luau Runtime, 18 Strict-Validated Scripts & Validator (`plugins/luau/`, `scripts/`) | **Live & Verified** | `vise-luau.asi` (`KERNEL32.dll`-only static runtime) & `libvise-luau.so` (Luau `0.748`) with `vise.events`, `vise.storage`, `vise.input`, `vise.stats()`, `vise.version()`, `vise.platform()`, **18** strict-validated `.luau` scripts (`validate-luau-scripts.py --strict --check`, **31** unit tests), Windows + Linux Luau CTests |
| Tooling, Examples, Developer Portal & CI (`scripts/`, `examples/`, `site/`) | **CI Verified** | `vise-manage.{py,ps1,sh}` (`install`/`doctor`/`plugins`/`scripts`/`new-mod`/`lookup`/`validate`), `create-vise-mod.{ps1,sh}`, [`examples/cpp-native-mod/`](examples/cpp-native-mod/), [`examples/cpp-telemetry-hud/`](examples/cpp-telemetry-hud/), GitHub Pages portal ([`site/`](site/)), **48** offline/ABI/unit CTest suites + **31** strict Luau validator tests & CLI unit tests |

---

## Architecture

```mermaid
flowchart LR
    subgraph WinLive["Windows x64 Runtime (Verified on 1.0.2.1)"]
        WinRunner["Windows Runner (ReVIctory / Vesper / VIctory)"] --> Proxy["xinput1_4.dll Proxy"]
        Proxy --> CoreDLL["vise_core.dll + SEH Fault Guard + profiles/natives.1.0.2.1.json"]
        CoreDLL -- "x64 Inline Hook (0x03DE2550)" --> ScriptThread["Game Script Thread + 6,829 Verified Natives"]
    end

    subgraph LinuxLive["Linux x64 Runtime (ubuntu-latest CI Verified)"]
        LinuxRunner["Linux Runner (xmem / Linux Vesper)"] -- "LD_PRELOAD" --> CoreSO["libvise_core.so (POSIX Signal Guard + ms_abi)"]
        CoreSO -- "W^X Inline Hook (0x03DE2550)" --> ScriptThread
    end

    subgraph Offline["Automated Offline Test Suite (48 CTests — Win + Linux CI)"]
        OfflineHost["Offline Hosts (smoke / demo / sdk-host / dx12-fixture)"] --> OfflineCore["vise::offline_core"]
    end

    CoreDLL -- "C ABI 1.1" --> ViseMenu["vise-menu.asi (D3D11 Click-Through Overlay + XInput)"]
    CoreDLL -- "C ABI 1.1" --> NativeMods["plugins/*.asi (C11 / C++20)"]
    CoreSO -- "C ABI 1.1" --> LinuxMods["plugins/*.so (C11 / C++20)"]
    CoreDLL -- "C ABI 1.1" --> LuauASI["vise-luau.asi (KERNEL32-only)"]
    CoreSO -- "C ABI 1.1" --> LuauSO["libvise-luau.so"]
    OfflineCore -- "C ABI 1.1" --> NativeMods
    OfflineCore -- "C ABI 1.1" --> LuauASI
    OfflineCore -- "C ABI 1.1" --> LuauSO
    LuauASI --> Scripts["scripts/*.luau (Hot-Reload + events + storage + input + native + ui)"]
    LuauSO --> Scripts
```

For design details, lifetime rules, and GTA VI engine internals, see [docs/architecture.md](docs/architecture.md), [docs/architecture/gta6-scarlett-ecs-reference.md](docs/architecture/gta6-scarlett-ecs-reference.md), [docs/abi.md](docs/abi.md), [docs/natives-abi-1.1.md](docs/natives-abi-1.1.md), and [docs/linux-runner-guide.md](docs/linux-runner-guide.md).

---

## Quick Install & Diagnostics (`vise-manage`)

Use the zero-dependency Python 3 CLI (`scripts/vise-manage.py` via `vise-manage.ps1` / `vise-manage.sh`) to install VISE safely, diagnose runner health and `vise.log`, toggle plugins/scripts, scaffold a new mod, search the `1.0.2.1` native/asset catalogs offline (`lookup`), or strict-validate Luau scripts (`validate`) — see [docs/installer-cli.md](docs/installer-cli.md) and [docs/getting-started.md](docs/getting-started.md):

```powershell
# Windows (ReVIctory / Vesper) — preview install, install, diagnose, and lookup natives offline
.\scripts\vise-manage.ps1 install  --target "F:\gta6\ReVIctory" --bundle .\VISE-Runner-Bundle-windows-x64.zip --dry-run
.\scripts\vise-manage.ps1 install  --target "F:\gta6\ReVIctory" --bundle .\VISE-Runner-Bundle-windows-x64.zip
.\scripts\vise-manage.ps1 doctor   --target "F:\gta6\ReVIctory"
.\scripts\vise-manage.ps1 lookup   SET_PLAYER_WANTED_LEVEL
.\scripts\vise-manage.ps1 validate --strict --check
```

```bash
# Linux (xmem / Linux Vesper) — install tarball, run diagnostics, and launch
./scripts/vise-manage.sh install --target /opt/xmem --bundle ./VISE-Linux-Runner-Bundle-linux-x64.tar.gz
./scripts/vise-manage.sh doctor  --target /opt/xmem
LD_PRELOAD=/opt/xmem/libvise_core.so /opt/xmem/xmem --game /path/to/game_scarlett_master.exe
```

---

## Writing a Mod

### 1-Command Mod Scaffolder (C++20 / C11 / Luau)

Generate a ready-to-build **C++20**, **C11**, or **Luau** (pre-configured with VS Code `luau-lsp`) mod in one command using [`scripts/create-vise-mod.ps1`](scripts/create-vise-mod.ps1), [`scripts/create-vise-mod.sh`](scripts/create-vise-mod.sh), or `vise-manage new-mod`:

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

### Luau Scripts (Hot Reload + `events` / `storage` / `input` + 18 Validated Scripts)

Drop any `.luau` file into `scripts/` on Windows (`vise-luau.asi`, `KERNEL32.dll`-only) or Linux (`libvise-luau.so`) — edits hot-reload automatically on the next debounced tick with syntax/runtime errors isolated per script. Copy [`sdk/vscode/settings.recommended.json`](sdk/vscode/settings.recommended.json) and snippets from [`sdk/vscode/`](sdk/vscode/) for full `luau-lsp` IntelliSense against [`sdk/luau/vise.d.luau`](sdk/luau/vise.d.luau), and lint scripts statically before launching:

```bash
python scripts/validate-luau-scripts.py --strict --check
```

Explore [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) (`model_hash64()` MurmurHash3_x64_128 + entity/world helpers) and all **18** strict-validated `.luau` scripts (see [`scripts/examples/README.md`](scripts/examples/README.md) for the complete hotkey table), including:
- [`leonida_tour.luau`](scripts/examples/leonida_tour.luau) — Guided sightseeing tour across 10 binary-verified `1.0.2.1` Leonida landmarks with `vise.storage` memory & `vise.events` broadcasts
- [`stunt_vehicle_plus.luau`](scripts/examples/stunt_vehicle_plus.luau) — Rocket boost, car jump, instant flip & 6-tyre repair, and siren/fullbeam lightshow
- [`storm_director.luau`](scripts/examples/storm_director.luau) — Vice Coast hurricane & Beaufort ocean wave director (`0`–`12`) with `leonida_tour:arrived` coastal synergy
- [`gravity_sandbox.luau`](scripts/examples/gravity_sandbox.luau) — Camera-aimed gravity wells (radian `GET_GAMEPLAY_CAM_ROT`), zero-gravity float, and slow-mo bullet time
- [`native_inspector.luau`](scripts/examples/native_inspector.luau) — Live entity/coord/heading/model/protagonist inspector with persistent JSON bookmarks & `"inspector:snapshot"` events
- [`protagonist_switcher.luau`](scripts/examples/protagonist_switcher.luau) — Safe synchronous Path A `Jason <-> Lucia` switcher (`PLAYER::_CHANGE_PLAYER_TO_PED`, zero TLS crash risk)
- Plus [`super_powers.luau`](scripts/examples/super_powers.luau), [`session_logger_hud.luau`](scripts/examples/session_logger_hud.luau), [`freecam.luau`](scripts/examples/freecam.luau), [`chaos_guns.luau`](scripts/examples/chaos_guns.luau), [`world_director.luau`](scripts/examples/world_director.luau), [`vehicle_sandbox.luau`](scripts/examples/vehicle_sandbox.luau), [`ped_companions.luau`](scripts/examples/ped_companions.luau), [`vise_trainer.luau`](scripts/examples/vise_trainer.luau), [`custom_hud_example.luau`](scripts/examples/custom_hud_example.luau), [`heartbeat.luau`](scripts/examples/heartbeat.luau), and [`state_machine.luau`](scripts/examples/state_machine.luau).

```lua
if not vise.native.available() then
    vise.log("natives unavailable; running offline")
    return
end

vise.on_tick(function()
    if vise.input.just_pressed("F8") then
        local ok_h, h = pcall(vise.native.call, "CLOCK::GET_CLOCK_HOURS", "->i32")
        local ok_m, m = pcall(vise.native.call, "CLOCK::GET_CLOCK_MINUTES", "->i32")
        if ok_h and ok_m then
            local next_h = (h + 2) % 24
            pcall(vise.native.call, "CLOCK::SET_CLOCK_TIME", "i32,i32,i32,b->", next_h, m, 0, false)
            vise.storage.set("last_hour", next_h)
            vise.events.emit("clock:advanced", { hour = next_h, minute = m })
            vise.log(string.format("Clock -> %02d:%02d", next_h, m))
        end
    end
end)
```

### Native C++20 Plugin (`.asi` / `.so` with `<vise_game.hpp>` & `<vise_natives.hpp>`)

Scaffold with `create-vise-mod` or start from VISE's two complete standalone C++20 example mods — [`examples/cpp-native-mod/`](examples/cpp-native-mod/) and [`examples/cpp-telemetry-hud/`](examples/cpp-telemetry-hud/) — using header-only [`<vise_game.hpp>`](sdk/include/vise_game.hpp) (`Protagonist`, `Player`, `Ped`, `Entity`, `Vehicle`, `Fire`, `Audio`, `Object`, `Graphics`, `Camera`, `Map`, `Streaming`, `Weapon`, `Inventory`, `Water`, `Clock`, `World`, `Task`):

```cpp
#include <vise_game.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};

void VISE_CALL on_tick(void*, double)
{
    const vise::game::NativeInvoker inv(g_host);
    if (!inv.ready())
        return;

    const auto player = vise::game::Player::local(inv);
    if (const auto veh = player.current_vehicle(); veh.valid()) {
        veh.add_mod_item("NITROUS_BOOST_BASIC"); // 1.0.2.1 hash-addressed Mod Shop
        veh.repair();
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

# Build and run all 48 offline/ABI/unit CTests in Release
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error

# Run Python validator (31 unit tests) & CLI unit suites
python scripts/validate-luau-scripts.py --strict --check
python scripts/test-validate-luau.py
python scripts/test-vise-manage.py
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

#### Package & Verify Distribution Archives

```powershell
# Standalone offline Luau + SDK ZIP (KERNEL32.dll-only binaries)
cpack --config build/CPackConfig.cmake -C Release -B build/dist
./scripts/verify-offline-luau-package.ps1 `
  -Archive build/dist/VISE-Offline-Luau-0.1.0-windows-x64.zip `
  -BuiltPlugin build/plugins/luau/Release/vise-luau.asi `
  -BuiltDemo build/hosts/offline-demo/Release/vise-offline-demo.exe `
  -BuiltSdkHost build/hosts/offline-demo/Release/vise-sdk-host.exe

# Drop-in Windows runner bundle ZIP (includes 6,829-native 1.0.2.1 catalog, vise-menu.asi, and Luau scripts)
powershell -ExecutionPolicy Bypass -File ./scripts/package-runner-bundle.ps1 -BuildDir build -Config Release
```

```bash
# Drop-in Linux runner bundle tarball (libvise_core.so, libvise-luau.so, profiles, scripts)
./scripts/package-linux-bundle.sh --build-dir build-linux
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
| [`sdk/`](sdk/) | Public C11 ABI `1.1` (`vise.h`), C++20 wrapper (`vise.hpp`), 6,829-native catalog (`vise_natives.hpp`), high-level C++20 SDK (`vise_game.hpp`), Luau LSP types (`sdk/luau/vise.d.luau`), VS Code Modder Kit (`sdk/vscode/`), CMake package config |
| [`core/`](core/) | Static `vise::offline_core` (scanners, inline hook, 128B AVX2 return buffer, `vise.ini`, native registry, Win32 fibers, cross-platform Windows SEH & Linux POSIX fault guard with crash telemetry), opt-in `vise::dx12_overlay`, and `vise_core.dll` |
| [`adapters/`](adapters/) | Windows `xinput1_4.dll` proxy adapter (`adapters/xinput1_4/`) and native Linux `LD_PRELOAD` runtime `libvise_core.so` (`adapters/linux_preload/`) |
| [`plugins/vise-menu/`](plugins/vise-menu/) | Clean-room first-party MIT trainer (`vise-menu.asi`): 6-star wanted, 6-zone body armour, Explosive/Fire Ammo cheats, outgoing One-Hit Kill, Longarm Carry Limit `2..50`, Wallet/Bank/Stash cash, normalized `[0..1]` vehicle health/dirt + Infinite Nitrous/Fuel, Beaufort waves & Flood Leonida, verified `ePedScriptConfigFlags`, 329 vehicles (25 classes), 106 weapons, 27 Leonida landmarks, 59 verified explosions, safe Path A swap, Vehicle Mod Shop, Radio/AnimPostFX, XInput gamepad nav, Live Telemetry HUD, Luau Script Manager |
| [`plugins/luau/`](plugins/luau/) | First-party bounded Luau `0.748` plugin (`vise-luau.asi` `KERNEL32.dll`-only on Windows, `libvise-luau.so` on Linux: `vise.events`, `vise.storage`, `vise.input`, `vise.stats()`, `vise.version()`, `vise.platform()`, `vise.native`, `vise.ui`, `vise.joaat`, debounced hot reload) |
| [`plugins/hello-asi/`](plugins/hello-asi/) | Minimal example native `.asi` plugin |
| [`examples/`](examples/) | Standalone C++20 example mods: [`examples/cpp-native-mod/`](examples/cpp-native-mod/) and [`examples/cpp-telemetry-hud/`](examples/cpp-telemetry-hud/) |
| [`profiles/`](profiles/) | Per-build JSON profiles (`1.0.2.1.json`) and synced 6,829-entry `1.0.2.1` native catalog (`natives.1.0.2.1.json`) |
| [`hosts/`](hosts/) | Offline smoke host, automated 48-suite CTest harness, `vise-offline-demo`, `vise-sdk-host`, and standalone DX12 fixture |
| [`scripts/`](scripts/) | `vise-manage.{py,ps1,sh}` CLI (`install`/`doctor`/`plugins`/`scripts`/`new-mod`/`lookup`/`validate`), `create-vise-mod.{ps1,sh}` scaffolders, `validate-luau-scripts.py` (31 unit tests), `sync-vi-natives.py` / `export-vi-natives-patch.py`, RE extractors (`discover-unnamed-natives.py`, `dump-ecs-components.py`), portal builder (`build-docs-site.py`), helper lib ([`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau)), and **18** strict-validated `.luau` scripts ([`scripts/examples/`](scripts/examples/)) |
| [`site/`](site/) | Interactive GitHub Pages Developer Portal (searchable 6,829-native browser, asset/vehicle/weapon/map tables, ECS explorer, CLI/SDK/Luau quickstarts) |
| [`docs/`](docs/) | Getting started, modding guide, CLI docs, release notes, ABI/architecture specs, Linux guide, `ragetools` 100.0% ABI diff report & JSON patch, GTA VI ECS reference ([`docs/architecture/`](docs/architecture/)), 10 deep RE subsystem references + unnamed native discovery ([`docs/re-deep/`](docs/re-deep/)), and disassembly shards ([`docs/re-shards/`](docs/re-shards/)) |

## Documentation

### Start Here & Modding Guides
- [Getting Started Guide](docs/getting-started.md) — End-to-end Windows & Linux setup (`vise-manage` or manual drop-in), `vise-menu.asi` keyboard + Xbox gamepad controls, running & validating Luau scripts, and creating your first mod
- [Release Notes (`v0.2.0`)](docs/releases/v0.2.0.md) — Complete changelog, verified metrics, RE breakthroughs, and quickstart install steps
- [Modding Guide](docs/modding-guide.md) — 1-command scaffolders, Luau API (`events`/`storage`/`input`/`stats`/`native`/`ui`), VS Code Modder Kit (`sdk/vscode/`), static validator, C++20 `<vise_game.hpp>` & C11 mods, **GTA VI `1.0.2.1` Modder Gotchas**, `vise.ini`, and crash diagnostics
- [Installer, Diagnostics Doctor & Mod Manager CLI (`vise-manage`)](docs/installer-cli.md) — `install`, `doctor`, `plugins`, `scripts`, `new-mod`, `lookup`, `validate`, and `--json` automation schemas
- [VISE Menu (`vise-menu.asi`)](plugins/vise-menu/README.md) — Controls, themes, menu tree, and build/test commands
- [Luau Mod Starter Pack & Helper Library](scripts/examples/README.md) — [`scripts/lib/vise_helpers.luau`](scripts/lib/vise_helpers.luau) + all showcase `.luau` mods and hotkeys
- [C++20 Native Mod Template](examples/cpp-native-mod/README.md) — Standalone C++20 `.asi` template with `<vise_game.hpp>` and `<vise_natives.hpp>`
- [C++20 Telemetry HUD Example](examples/cpp-telemetry-hud/README.md) — Standalone zero-ImGui C++20 telemetry HUD with radian->compass math, Leonida regions, and unit tests
- [Linux Compatibility Runner Guide (`LD_PRELOAD`)](docs/linux-runner-guide.md) — Building and running `libvise_core.so` and `libvise-luau.so` on Linux x86_64 (`xmem` / Linux Vesper)

### GTA VI `1.0.2.1` Reverse Engineering & Native Catalogs (10 Deep Binary RE References)
- [GTA VI `1.0.2.1` ECS & Engine Architecture Reference](docs/architecture/gta6-scarlett-ecs-reference.md) — `scrThread` VM (`0x03DE2550`), **494** fixed-domain ECS accessors (159 IDs) + **357** polymorphic accessors (68 global IDs), MM3-64 vs JOAAT32 hashing, async vehicle creation, and inventory/wallet/weapon transactions
- [GTA VI `1.0.2.1` Master ABI Diff Report (`ragetools/vi-natives`)](docs/ragetools-diff-report.md) — **6,829 / 6,829 (100.0%)** disassembly audit across 58 namespaces cataloging **1,051** deduplicated discrepancies (**55** crash/overflow hazards, 119 64-bit hash fixes, 109 NOOP/const stubs, **11/11** `signature-differs` resolved)
- [Machine-Importable `vi-natives` ABI Patch (`ragetools-pr-patches.json`)](docs/ragetools-pr-patches.json) — Deterministic `vise.vi-natives-abi-audit.v1` JSON patch catalog generated by [`scripts/export-vi-natives-patch.py`](scripts/export-vi-natives-patch.py)
- [Binary-Proven Unnamed Native Discovery Report](docs/re-deep/discovered-unnamed-natives.md) — **349** newly identified `_0x...` handlers (**244 `HIGH`** + **105 `MEDIUM`**) across 15 modding namespaces
- [Deep RE 1: Ped, 329-Vehicle & Leonida Map Catalog](docs/re-deep/scarlett-1.0.2.1-assets.md) — 329 verified vehicles across 25 classes, `SET_PLAYER_MODEL` dead ring buffer, `PED::_CREATE_PED_OUTFIT`, and exact Leonida bounds (`X ∈ [-10156, +4712], Y ∈ [-8574, +10742]`)
- [Deep RE 2: Player Swap (`Jason <-> Lucia`), `PersChar` & Vehicle Mod Shop](docs/re-deep/player-swap-and-mods-1.0.2.1.md) — Real swap core (`0x01EBA830`), Path A vs Path B, `scriptResourceId = -1` crash trap, and `CVehicleModComponent` offset-heap catalogs
- [Deep RE 3: Explosions, Radio & Weapons/Ammo](docs/re-deep/explosions-radio-weapons-1.0.2.1.md) — 69 `eExplosionTag` entries (59 dual-hash verified), 7-cell `FIRE::ADD_EXPLOSION`, 79 `RadioGenre` entries & JOAAT32 `AUDIO::` radio APIs, and weapon/ammo registries
- [Deep RE 4: Timecycles, AnimPostFX, Interiors / IPLs & Props](docs/re-deep/interiors-props-timecycles-1.0.2.1.md) — 17 timecycle hashes, 39 AnimPostFX stack hashes, all 27 `INTERIOR::` natives, 64-bit `MM3-64` IPLs, and `OBJECT::CREATE_OBJECT` `+0x28` padding slot
- [Deep RE 5: Wanted / Law System, Police Dispatch & Core Sandbox ABIs](docs/re-deep/law-peds-world-1.0.2.1.md) — 6-star wanted cap (`0..6`, `CPedECS_C4A`, `CIncident`), Ped-handle `PLAYER::` wanted ABI, 14-entry `DispatchType` (K9/OnFoot/Plane), `PED::SET_PED_ARMOUR` expiry-timer trap vs 6-zone armour, and lock-free `alignas(16)` ground-Z
- [Deep RE 6: Camera, HUD / Blips / Waypoints & Model / World Streaming](docs/re-deep/cam-hud-streaming-1.0.2.1.md) — 100 audited `CAMERA::`/`MAP::`/`HUD::`/`STREAMING::` natives, radian rotations vs degree FOV `[1..130]`, `SET_CAM_COORD`/`ROT` trailing dirty flags, `HUD::_SET_NEW_WAYPOINT_AT_COORD` unpacked-`f32` trap, and `NEW_LOAD_SCENE_STOP` misnaming
- [Deep RE 7: Vehicle Physics, Handling, Nitrous/Fuel, Doors/Windows & Lights](docs/re-deep/vehicle-physics-controls-1.0.2.1.md) — 90 audited `VEHICLE::` natives, normalized `[0..1]` engine/body/petrol health & dirt level, `SET_VEHICLE_LIGHTS` `1/2` only, multi-tank fuel & `CVehicleECS_C12` nitrous, and 10 extracted `parEnumData` tables (`eVehicleClass` `0..29`)
- [Deep RE 8: Inventory, Weapon Slot Limits, Money/Wallet & Combat Cheats](docs/re-deep/inventory-weapons-combat-1.0.2.1.md) — 97 `INVENTORY::` natives, 2-longarm / 2-shortarm carry caps (`_SET_LONGARM_CARRY_LIMIT` `2..50`), Wallet/Bank/Stash `PATHSET_PLAYER_CURRENCY*` (`MONEY::` removed), native `CPlayerInfo+0x10A` Explosive/Fire Ammo cheats, `SET_AMMO_IN_CLIP` `Guid*` break, and incoming-only `_SET_TOTAL_PED_DAMAGE_MODIFIER`
- [Deep RE 9: Weather, Wind, Wetness, Clock/Time & Water/Ocean Systems](docs/re-deep/weather-time-water-1.0.2.1.md) — 64 `MISC::` weather/wind/wetness natives, unified 7-arg `SET_WEATHER_TYPE`, orphaned `SET_RAIN`, misnamed `SET_WIND_DIRECTION` wetness override, 4-arg `CLOCK::SET_CLOCK_TIME` (2h default day), Beaufort ocean waves (`-1..12`), and Flood Leonida global water height offset
- [Deep RE 10: Ped Config/Combat Flags, Ragdoll/Euphoria & Anim/Scenario Tasks](docs/re-deep/ped-flags-anims-tasks-1.0.2.1.md) — 1,116 `ePedScriptConfigFlags` (`6=Seatbelt`, `51=PreventAutoShuffle`, `209=NoCriticalHits`, `211=DrownsInWater`, `540=InfiniteStamina`), `SET_PED_RESET_FLAG` & `TASK_PLAY_ANIM` removals, `eCombatAttributes` (`163` entries), `JOAAT32` anim dicts, and scenario/task ABI traps
- [GTA VI Native Catalog Sync (`ragetools/vi-natives`)](docs/ragetools-sync.md) — Sync workflow, confidence tiers, `vise_natives.hpp`, and `vise.d.luau`
- [GTA VI `1.0.2.1` Disassembly-Verified Natives](docs/natives-verified-1.0.2.1.md) — Executive summary and index of all 9 subsystem disassembly shards in [`docs/re-shards/`](docs/re-shards/)

### Framework Internals & Verification
- [Natives & Interface Invocation (`C ABI 1.1`)](docs/natives-abi-1.1.md) — Append-only native & typed interface dispatch spec and JSON native map format
- [Architecture Overview](docs/architecture.md) — Process model, boot sequence, profiles, script-thread hook, and overlay design
- [C ABI Specification](docs/abi.md) — Versioning, calling conventions, entry/shutdown contract, handles, and string views
- [Runner Integration Guide](docs/runner-integration.md) — Drop-in `xinput1_4.dll` layout, mapped-PE boot lifecycle, DX12 host notes, and reversible staging
- [Offline Core Contract](core/README.md) — Session ownership, core internals, fault isolation, DX12 overlay host, and `vise_core.dll` runtime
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
