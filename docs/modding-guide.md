# Building Mods for VISE

This guide covers writing and testing both **Luau scripts** (`.luau`) with VS Code IntelliSense (`sdk/luau/vise.d.luau`) and **native plugins** (`.asi` on Windows x64 or `.so` on Linux x64 in C++20 or C11) against VISE's public `C ABI 1.1`, invoking any of the **6,829** binary-verified `1.0.2.1` natives via `<vise_natives.hpp>` or `vise.native.*`, building HUD/menu overlays, configuring `vise.ini`, and diagnosing plugin load errors.

For deeper specifications, see the [C ABI Specification](abi.md), [Natives & Interface Invocation (ABI 1.1)](natives-abi-1.1.md), [GTA VI Native Catalog Sync (`ragetools/vi-natives`)](ragetools-sync.md), [Linux Compatibility Runner Guide (`LD_PRELOAD`)](linux-runner-guide.md), [Luau Plugin Guide](../plugins/luau/README.md), and [Runner Integration Guide](runner-integration.md).

---

## Quick-Start: Generate a Mod in One Command

Scaffold a ready-to-build **C++20**, **strict C11**, or **hot-reloadable Luau** mod with zero external dependencies using [`scripts/create-vise-mod.ps1`](../scripts/create-vise-mod.ps1) (Windows PowerShell 5.1 & 7) or [`scripts/create-vise-mod.sh`](../scripts/create-vise-mod.sh) (Linux / macOS / Git Bash):

**Windows (PowerShell):**

```powershell
# C++20 native plugin (.asi / .so) with <vise.hpp> + <vise_natives.hpp>
.\scripts\create-vise-mod.ps1 -Name MyMod -Language cpp -OutDir .\my-mod -Author "YourName"

# Strict C11 native plugin (.asi / .so) with <vise.h>
.\scripts\create-vise-mod.ps1 -Name MyCMod -Language c -OutDir .\my-c-mod -Author "YourName"

# Hot-reloadable Luau mod with HUD/menu callbacks + luau-lsp VS Code config
.\scripts\create-vise-mod.ps1 -Name MyLuauMod -Language luau -OutDir .\my-luau-mod -Author "YourName"
```

**Linux / Bash:**

```bash
./scripts/create-vise-mod.sh --name MyMod --lang cpp --out ./my-mod --author "YourName"
./scripts/create-vise-mod.sh --name MyCMod --lang c --out ./my-c-mod --author "YourName"
./scripts/create-vise-mod.sh --name MyLuauMod --lang luau --out ./my-luau-mod --author "YourName"
```

| Template (`-Language` / `--lang`) | Generated Files | Highlights |
| :--- | :--- | :--- |
| `cpp` | `CMakeLists.txt`, `src/plugin.cpp`, `README.md` | C++20 ABI 1.1 plugin using `find_package(VISE 0.1 CONFIG)` or `VISE_ROOT/sdk/include`, compile-time `PLAYER`/`ENTITY`/`CLOCK` natives, offline-safe guard, `/W4 /WX` clean |
| `c` | `CMakeLists.txt`, `src/plugin.c`, `README.md` | Strict C11 ABI 1.1 plugin using `VISE_PLUGIN_ENTRY`/`VISE_PLUGIN_SHUTDOWN`, `register_tick`, `log`, and `resolve_native_name` |
| `luau` | `<slug>.luau`, `.luaurc`, `.vscode/settings.json`, `README.md` | Offline-safe starter with `vise.native.available()`, `vise.on_tick`, `vise.input.is_key_down` edge detection, `vise.ui.on_hud` + `vise.ui.on_menu`, and `luau-lsp` pointing to `sdk/luau/vise.d.luau` |

Both scaffolders validate the mod name, auto-detect the VISE SDK root (overridable via `-ViseRoot` / `--vise-root`), and refuse to overwrite a non-empty target directory unless `-Force` / `--force` is passed.

---

## 1. Quickstart with Luau

VISE's first-party Luau runtime (`vise-luau.asi`) runs on the same public C ABI as native `.asi` plugins and lets you iterate on scripts without a C/C++ compiler.

### VS Code Autocomplete (`luau-lsp` + `sdk/luau/vise.d.luau`)

Install the [Luau Language Server](https://marketplace.visualstudio.com/items?itemName=JohnnyMorganz.luau-lsp) extension in VS Code and point it at VISE's generated type definitions in `.vscode/settings.json`:

```json
{
  "luau-lsp.types.definitionFiles": [
    "sdk/luau/vise.d.luau"
  ]
}
```

This provides full hover docs, type checking, and autocomplete for `vise.log`, `vise.on_tick`, `vise.wait`, `WAIT`, `vise.joaat`, `vise.native.*`, `vise.input.*`, `vise.ui.*`, and **2,273** high-confidence GTA VI `1.0.2.1` native names across 18 core namespaces (all 6,829 synced natives remain callable by name or `"0x..."` hash at runtime).

### Luau Mod Starter Pack (`scripts/examples/`)

VISE ships a ready-to-drop starter pack in [`scripts/examples/`](../scripts/examples/) (see [`scripts/examples/README.md`](../scripts/examples/README.md) for the full hotkey matrix):

| Script | Highlights |
| :--- | :--- |
| [`freecam.luau`](../scripts/examples/freecam.luau) | Smooth 6-DoF cinematic camera with roll, FOV zoom, streaming focus, and teleport-to-camera (`F7`) |
| [`chaos_guns.luau`](../scripts/examples/chaos_guns.luau) | Weapon effects cycler (**Teleport / Explosion / Lightning Strike Gun**) + color-coded `vise.ui.*` HUD badge (`F9`) |
| [`world_director.luau`](../scripts/examples/world_director.luau) | Weather, Clock, Slow-Mo, Rain/Wind, Lightning, and City Blackout studio panel + status bar (`F6`/`F8`/`F10`/`F11`) |
| [`vehicle_sandbox.luau`](../scripts/examples/vehicle_sandbox.luau) | Smooth Nitro Boost (`Hold E`), Instant Repair & Wash (`F5`), Auto-Flip, and pure-Luau Digital Speedometer HUD |
| [`vise_trainer.luau`](../scripts/examples/vise_trainer.luau) | All-in-one showcase trainer (Godmode, Never Wanted, Infinite Ammo, Waypoint TP, Vehicle Boost/Repair, Clock, Slow-Mo) |
| [`custom_hud_example.luau`](../scripts/examples/custom_hud_example.luau) | Custom-styled *Neon Dusk* floating `vise.ui.on_menu` window paired with a screen-space telemetry HUD |

Every example runs cleanly in offline hosts (`vise.native.available() == false`) and hot-reloads live when saved in your watched `scripts/` directory.

### Live Watch Loop with `vise-offline-demo.exe`

Extract the Windows x64 package (or use your local build output) and launch watch mode against a writable script directory:

```powershell
New-Item -ItemType Directory -Path '.\my-scripts' -Force | Out-Null
Copy-Item -LiteralPath '.\scripts\examples\world_director.luau' -Destination '.\my-scripts\world_director.luau'
.\bin\vise-offline-demo.exe --watch '.\my-scripts'
```

You can also watch [`scripts/examples/heartbeat.luau`](../scripts/examples/heartbeat.luau) or [`scripts/examples/state_machine.luau`](../scripts/examples/state_machine.luau), or pass `.\scripts\examples` directly to verify the entire starter pack.

In watch mode:

- Pressing **Enter** dispatches two `250 ms` host ticks (`500 ms` total host time). Host time does not advance while you edit or sit at the `watch>` prompt.
- Saving a `.luau` file triggers hot reload once the watcher observes two matching snapshots at least `250 ms` of host time apart.
- Type `quit` to stop the host cleanly. Watch mode never modifies or deletes your files.

### Luau Script API

Every `.luau` file runs inside its own isolated VM initialized with only the VISE bindings:

| Binding | Signature | Behavior |
| :--- | :--- | :--- |
| `vise.log` | `vise.log(message)` | Logs an info message to the host console or `vise.log`. Truncated to `256` bytes. |
| `vise.on_tick` | `vise.on_tick(function(dt) ... end)` | Registers a tick handler during top-level initialization. Handlers run in registration order. |
| `WAIT` / `vise.wait` | `WAIT(ms)` or `vise.wait(ms)` | Yields the active tick handler for `0` to `60000` ms of positive finite host time. `WAIT(0)` still yields until the next tick. |
| `vise.joaat` | `vise.joaat(text): number` | Case-insensitive ASCII Jenkins One-At-A-Time hash (unsigned 32-bit), matching `vise::core::joaat`. |
| `vise.native.available` | `vise.native.available(): boolean` | Returns `true` when the host exposes the `"natives"` capability (ABI 1.1). |
| `vise.native.resolve` | `vise.native.resolve(name): string?` | Resolves any of the 6,829 canonical native names (e.g. `"PLAYER::PLAYER_PED_ID"`) to an uppercase `"0x%016llX"` hex string, or `nil` if unavailable / not found. |
| `vise.native.handle_valid` | `vise.native.handle_valid(handle): boolean` | Returns `true` iff `handle` is a 16-byte raw string with at least one non-zero byte. |
| `vise.native.call` | `vise.native.call(target, sig, ...)` | Invokes a native on the active script tick by `"0x..."` hex hash or canonical name using compact slot signature `"<args>-><rets>"` (`i32`, `u32`, `b`/`bool`, `f32`, `i64`, `u64`, `h`/`handle`, `v3`/`vec3`). Non-`VISE_OK` status raises a contained Luau error catchable with `pcall`. |
| `vise.native.interface_call` | `vise.native.interface_call(type_id, slot, sig, ...)` | Invokes a typed interface virtual-slot method on the active script tick with the same signature marshaling as `vise.native.call`. |
| `vise.input.is_key_down` | `vise.input.is_key_down(vk): boolean` | Checks whether Windows virtual key `vk` (e.g. `0x73` for `F4`) is currently held (`false` when unavailable). |
| `vise.ui.on_menu` / `vise.ui.on_hud` | `vise.ui.on_menu(fn)` / `vise.ui.on_hud(fn)` | Registers overlay menu or always-on screen-space HUD draw callbacks (`draw_rect`, `draw_text`, buttons, checkboxes, sliders — see [`sdk/luau/vise.d.luau`](../sdk/luau/vise.d.luau) and [`custom_hud_example.luau`](../scripts/examples/custom_hud_example.luau)). Never call `vise.native.*` inside UI callbacks; read cached state and queue flags for `vise.on_tick`. |

#### Calling Natives & Checking Hotkeys in Luau

Always gate native calls on `vise.native.available()`, wrap calls in `pcall` inside a tick handler (never at top-level init or inside `vise.ui.*` callbacks), and edge-trigger hotkeys with `vise.input.is_key_down(vk)`:

```lua
local VK_F4 = 0x73
local f4_was_down = false
local model_hash = vise.joaat("adder")

vise.log("model hash = " .. model_hash)

if not vise.native.available() then
    vise.log("natives unavailable on this host; staying idle")
    return
end

local ped_native = vise.native.resolve("PLAYER::PLAYER_PED_ID")

vise.on_tick(function()
    local f4_down = vise.input.is_key_down(VK_F4)
    if f4_down and not f4_was_down and ped_native then
        local ok, ped = pcall(vise.native.call, ped_native, "->h")
        if ok and vise.native.handle_valid(ped) then
            local ok_pos, x, y, z = pcall(vise.native.call, "ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
            if ok_pos then
                vise.log("player coords: " .. x .. ", " .. y .. ", " .. z)
            end
        end
    end
    f4_was_down = f4_down
end)
```

#### Coroutine & `dt` Semantics

- **Looping coroutine (`while true do ... WAIT(ms) ... end`)**: The handler stays yielded across ticks and resumes right after `WAIT(ms)` with its local variables preserved.
- **Returning handler (no loop)**: When a handler returns normally, its thread is released and it starts fresh on the next tick with that tick's `dt` (in seconds).

Combining a returning `dt` accumulator with a looping `vise.wait(1000)` handler lets you measure exact host time alongside fixed-interval logging (see [`scripts/examples/heartbeat.luau`](../scripts/examples/heartbeat.luau)):

```lua
local beats = 0
local ticks = 0
local elapsed_seconds = 0

vise.log("heartbeat ready: logging every 1000 ms of host time")

vise.on_tick(function()
    while true do
        vise.wait(1000)
        beats += 1
        vise.log("heartbeat #" .. beats .. " | host_time=" .. elapsed_seconds .. "s | ticks=" .. ticks)
    end
end)

vise.on_tick(function(dt)
    ticks += 1
    elapsed_seconds += dt
end)
```

For an example coordinating two `WAIT(ms)` handlers (a four-phase state machine and a peer watchdog), see [`scripts/examples/state_machine.luau`](../scripts/examples/state_machine.luau).

### Error Recovery & Last-Good Reload

- **Syntax or initialization errors**: `vise-luau.asi` compiles and initializes each edit inside a candidate VM before committing it. If compilation or top-level init fails, the candidate is discarded, an error is logged, and the previously active VM and its timers continue uninterrupted.
- **Undo preservation**: If a broken edit is rejected and you restore the exact previously running source, the existing VM and its in-flight timers remain intact without resetting.
- **Per-handler fault isolation**: A runtime error inside one tick handler retires only that handler and its timer; peer handlers in the same script keep ticking.
- **Clean replacement**: A valid edit replaces the script with a fresh interpreter and cancels timers from the previous version. Deleting a `.luau` file (once stable across two snapshots) retires that script and its timers.

### Sandbox Limits

The Luau interpreter starts with **no OS/IO libraries** (`os`, `io`, `debug`, `require`, `loadfile`, `dofile` are unavailable). Safe pure libraries (`math`, `string`, `table`, `bit32`) alongside the read-only `vise` table (`vise.native`, `vise.input`, `vise.ui`), `WAIT`, and `pcall` are exposed.

| Resource | Limit |
| :--- | :--- |
| Script source size (`VISE_LUAU_MAX_SOURCE_BYTES`) | `64 KiB` (`65,536` bytes) |
| Tick handlers per script | `8` (`vise.on_tick` allowed during init only) |
| Interpreter memory quota | `1 MiB` per script VM |
| Execution budget | `20,000` VM safepoints per init or handler resume |
| `WAIT(ms)` / `vise.wait(ms)` range | `0` to `60,000` ms (finite number) |
| Log budget | `16` buffered messages during init, `16` per tick, `256` bytes max per line |
| Watched directory | Up to `8` direct regular `.luau` files, `64` total directory entries, `250 ms` debounce |

---

## 2. Building a Native `.asi` / `.so` Mod (C++20 & C11)

Native plugins communicate with VISE strictly through the versioned C ABI (`sdk/include/vise.h`, currently **ABI 1.1**, strictly backward compatible with ABI 1.0 plugins). No C++ runtime objects, STL types, or exceptions cross the module boundary.

### Fastest Start: Standalone C++20 Template (`examples/cpp-native-mod/`)

The fastest way to start a native C++20 mod is to copy [`examples/cpp-native-mod/`](../examples/cpp-native-mod/) (see [`examples/cpp-native-mod/README.md`](../examples/cpp-native-mod/README.md)). It builds cleanly out of the box against either the repo's `sdk/include` or an installed VISE SDK with `/W4 /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Werror` (Clang/GCC):

```powershell
# Build directly against this repository's sdk/include
cmake -S examples/cpp-native-mod -B build/cpp-native-mod -G "Visual Studio 17 2022" -A x64
cmake --build build/cpp-native-mod --config Release
```

The template demonstrates `vise::Host`, `vise::fill_info`, high-level C++20 wrappers from `<vise_game.hpp>` (built over `<vise_natives.hpp>`), graceful offline execution in `vise-sdk-host.exe`, and zero static `user32.dll` imports.

### Obtaining the SDK

Choose either option:

1. **From the Windows x64 package ZIP**: Extract `VISE-Offline-Luau-0.1.0-windows-x64.zip`. It contains `include/`, relocatable CMake config files in `lib/cmake/VISE/`, sample projects in `examples/sdk-consumer/`, and `bin/vise-sdk-host.exe`.
2. **Header-only install from source**:

```powershell
cmake -S . -B build/sdk
cmake --install build/sdk --prefix "C:/path/to/VISE-SDK"
```

### CMake Project Setup

Point `CMAKE_PREFIX_PATH` at the extracted kit or installed SDK prefix, call `find_package(VISE 0.1 CONFIG REQUIRED)`, and link one of the header-only targets:

- `vise::sdk_cpp` — C++20 headers (`<vise.hpp>`, `<vise_natives.hpp>`, and `<vise_game.hpp>`)
- `vise::sdk` — Pure C11 public ABI (`<vise.h>`)
- `vise::luau_host_api` — Optional Luau cooperating-host header (`<vise_luau.h>`)

> [!NOTE]
> The CMake package version follows the `0.1` release line (`find_package(VISE 0.1 CONFIG REQUIRED)`), while the binary plugin contract is `C ABI 1.1` (`VISE_ABI_MAJOR == 1`, `VISE_ABI_MINOR == 1`). Compiled ABI `1.0` plugins remain compatible on `1.1` hosts. None of these header targets require linking a VISE runtime `.lib`.

```cmake
cmake_minimum_required(VERSION 3.24)
project(MyViseMod LANGUAGES C CXX)

find_package(VISE 0.1 CONFIG REQUIRED)

add_library(my_mod MODULE src/plugin.cpp)
target_link_libraries(my_mod PRIVATE vise::sdk_cpp)
set_target_properties(my_mod PROPERTIES
    PREFIX ""
    SUFFIX ".asi"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/modules"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/modules"
)
```

For a pure C11 plugin, link `vise::sdk` and require `c_std_11`:

```cmake
add_library(my_mod_c MODULE src/plugin.c)
target_link_libraries(my_mod_c PRIVATE vise::sdk)
target_compile_features(my_mod_c PRIVATE c_std_11)
set_target_properties(my_mod_c PROPERTIES PREFIX "" SUFFIX ".asi")
```

### High-Level C++20 SDK (`vise_game.hpp`)

For most C++20 mods, include [`<vise_game.hpp>`](../sdk/include/vise_game.hpp) instead of packing `vise::NativeCall` slots by hand. It is a pure portable C++20 header (zero `<Windows.h>` or third-party dependencies, `/W4 /WX` and `-Wall -Wextra -Wpedantic -Werror` clean) providing:

- **Compile-time (`constexpr`) hashes**: `vise::game::model_hash64("tempesta")` (64-bit case-insensitive MurmurHash3_x64_128 low64 for `CModelInfo` vehicle/ped/object keys) and `vise::game::joaat32("extrasunny")` (32-bit case-insensitive JOAAT for weather, weapons, and timecycles).
- **`vise::game::AlignedVec3`**: `alignas(16)` 4-float stack buffer for native out-pointers that write via aligned SIMD `vmovaps` stores (`GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD`, `GET_SHAPE_TEST_RESULT`).
- **`vise::game::NativeInvoker`**: Type-safe variadic `call<Ret>(hash, args...)`, `try_call<Ret>(...)`, and `invoke_void(...)` over `vise::Host` with automatic 16-byte `NativeHandle`, `Vec3`, scalar, and pointer marshaling.
- **Verified `1.0.2.1` domain wrappers**: `Player`, `Entity`, `Vehicle`, `World`, `Camera`, and `Weapon` — including explicit `heading_rad()` / `heading_deg()`, `cam_rot_rad()` / `cam_forward()` helpers (GTA VI `1.0.2.1` returns radians for entity heading and gameplay camera rotation).

```cpp
#include <vise_game.hpp>

void VISE_CALL on_tick(void* /*user*/, double /*dt_seconds*/)
{
    const vise::game::NativeInvoker inv(g_host);
    if (!inv.ready())
        return;

    const auto player = vise::game::Player::local(inv);
    const vise::game::World world(inv);
    const vise::game::Camera cam(inv);

    player.set_invincible(true);
    world.set_clock_time(18, 30);
    world.set_weather("extrasunny");

    const float heading_deg = player.heading_deg();
    const vise::Vec3 look_dir = cam.cam_forward();
    if (const auto veh = player.current_vehicle(); veh.valid()) {
        veh.repair();
        veh.wash();
    }
    (void)heading_deg;
    (void)look_dir;
}
```

### Compile-Time GTA VI Natives (`<vise_natives.hpp>`) & `vise::NativeCall`

In ABI 1.1 (`VISE_ABI_MINOR == 1`), include [`<vise_natives.hpp>`](../sdk/include/vise_natives.hpp) alongside `<vise.hpp>` to invoke any of the **6,829** binary-verified `1.0.2.1` natives (synced with `ragetools/vi-natives` across 58 namespaces) without string lookups at runtime:

- `vise_natives.hpp` is header-only (`<cstddef>` and `<cstdint>` only) and compiles warning-free under `/W4 /WX /std:c++20` even after `<Windows.h>`.
- Every constant lives under `vise::natives::<NAMESPACE>::<NAME>` (e.g., `vise::natives::PLAYER::PLAYER_PED_ID`, `vise::natives::ENTITY::GET_ENTITY_COORDS`, `vise::natives::WATER::_OVERRIDE_OCEAN_BEAUFORT_SCALE`).
- Native calls are strictly restricted to the active script tick — calling `invoke_native` or `invoke_interface` during init, overlay UI dispatch, or shutdown returns `VISE_ERR_UNAVAILABLE`.

```cpp
#include <vise.hpp>
#include <vise_natives.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};

void VISE_CALL on_tick(void* /*user*/, double /*dt_seconds*/)
{
    if (!g_host.has_natives())
        return;

    vise::NativeCall ped_call{};
    if (g_host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, ped_call) != VISE_OK)
        return;

    const vise::NativeHandle ped = ped_call.return_handle();
    if (!ped.valid())
        return;

    vise::NativeCall coords_call{};
    coords_call.push_handle(ped);
    coords_call.push_bool(true);
    if (g_host.invoke_native(vise::natives::ENTITY::GET_ENTITY_COORDS, coords_call) == VISE_OK) {
        const vise::Vec3 pos = coords_call.return_vec3();
        if (pos.z > 0.0f)
            g_host.log(VISE_LOG_INFO, "player above z=0");
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (g_host)
        return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, "native-probe", "0.2.0", "YourName");
        status != VISE_OK)
        return status;
    if (const auto status = api.register_tick(&on_tick, nullptr, &g_tick); status != VISE_OK)
        return status;

    g_host = api;
    g_host.log(VISE_LOG_INFO, "native-probe loaded");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g_host.get() != host)
        return;
    g_host.unregister_tick(g_tick);
    g_host = vise::Host(nullptr);
    g_tick = {};
}
```

#### Passing Pointer Out-Parameters in C++20

Unlike sandboxed Luau scripts, native C++20 plugins can pass aligned stack out-pointers as `uint64_t` argument slots for natives such as `WEAPON::GET_PED_LAST_WEAPON_IMPACT_COORD`:

```cpp
alignas(16) vise::Vec3 impact{};
vise::NativeCall call{};
call.push_handle(ped);
call.push_u64(reinterpret_cast<std::uintptr_t>(&impact));
if (g_host.invoke_native(vise::natives::WEAPON::GET_PED_LAST_WEAPON_IMPACT_COORD, call) == VISE_OK &&
    call.return_bool()) {
    // impact.x, impact.y, impact.z now contain the last bullet impact point.
}
```

You can also resolve names dynamically at init with `api.resolve_native_name("PLAYER::PLAYER_PED_ID", &hash)` when you prefer runtime name lookup over compile-time hashes.

### Pure C11 Plugin Entry & Shutdown

```c
#include <vise.h>

#include <string.h>

static const vise_host_api_v1 *g_host = NULL;
static vise_handle_t g_tick = {0, 0};

static vise_str_view_t str_view(const char *text)
{
    const vise_str_view_t result = {text, strlen(text)};
    return result;
}

static void VISE_CALL on_tick(void *user, double dt_seconds)
{
    (void)user;
    if (dt_seconds > 0.0)
        g_host->log(g_host->ctx, VISE_LOG_INFO, str_view("my-mod-c tick"));
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    int32_t has_tick = 0;
    vise_status_t status;

    if (!vise_host_compatible(host))
        return VISE_ERR_ABI_MISMATCH;
    if (!info || !host->log || !host->query_capability ||
        !host->register_tick || !host->unregister_tick)
        return VISE_ERR_INVALID_ARG;
    if (g_host != NULL)
        return VISE_ERR_ALREADY_REGISTERED;

    if (host->query_capability(host->ctx, str_view("script_tick"), &has_tick) != VISE_OK ||
        !has_tick)
        return VISE_ERR_NOT_SUPPORTED;

    status = host->register_tick(host->ctx, on_tick, NULL, &g_tick);
    if (status != VISE_OK)
        return status;

    *info = (vise_plugin_info_v1){
        sizeof(*info), VISE_ABI_MAJOR, VISE_ABI_MINOR,
        str_view("my-mod-c"), str_view("0.2.0"), str_view("YourName")
    };
    g_host = host;
    host->log(host->ctx, VISE_LOG_INFO, str_view("my-mod-c loaded"));
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1 *host)
{
    if (!g_host || host != g_host)
        return;
    if (host->unregister_tick(host->ctx, g_tick) == VISE_OK)
        host->log(host->ctx, VISE_LOG_INFO, str_view("my-mod-c shutdown"));
    g_host = NULL;
    g_tick.id = 0;
    g_tick.generation = 0;
}
```

#### Lifetime & Contract Rules

- Always call `api.check()` (C++) or `vise_host_compatible(host)` (C) before reading any function pointer on `host`.
- `info->name`, `info->version`, and `info->author` views must remain valid for the lifetime of the loaded module (string literals are safest). Never return a view with `data == NULL` and `len > 0`.
- If `vise_plugin_init` returns an error, release any resources you already registered before returning; the host does not call `vise_plugin_shutdown` for a failed init.
- Inside `vise_plugin_shutdown`, dispatch is paused: you may log and unregister handles, but you cannot register new ticks.

### Testing Locally with `vise-sdk-host.exe`

Build your `.asi` for Windows x64 and pass its **absolute path** to `vise-sdk-host.exe`:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=C:\path\to\VISE-SDK"
cmake --build build --config Release
$mod = (Resolve-Path -LiteralPath '.\build\modules\Release\my_mod.asi').Path
& 'C:\path\to\VISE-SDK\bin\vise-sdk-host.exe' $mod
```

`vise-sdk-host.exe` loads the module, runs `vise_plugin_init`, dispatches two ticks (`0.125` s and `0.25` s), invokes `vise_plugin_shutdown`, and runs a final verification tick (`0.375` s) to confirm callbacks were cleaned up. On failure it exits non-zero and prints a structured diagnostic on `stderr` prefixed with `VISE SDK host:`.

### Targeting Linux x86_64 Runners (`libvise_core.so` + `.so` Plugins)

VISE's native Linux `LD_PRELOAD` runtime (`libvise_core.so`, built from `adapters/linux_preload/`) loads `.so` plugins using the exact same `<vise.h>` / `<vise.hpp>` / `<vise_natives.hpp>` headers and C ABI `1.1` contract — no source changes are required for portable plugins:

```bash
# Compile a VISE ABI 1.1 plugin as a Linux shared object
g++ -std=c++20 -O2 -shared -fPIC -I sdk/include my_plugin.cpp -o plugins/my_plugin.so

# Launch a Linux compatibility runner (e.g. xmem / Linux Vesper) with libvise_core.so
LD_PRELOAD=./libvise_core.so ./xmem --game /path/to/game_scarlett_master.exe
```

See the [Linux Compatibility Runner Guide (`LD_PRELOAD`)](linux-runner-guide.md) for `libvise_core.so` build steps, `/proc/self/maps` PE64 discovery, `ms_abi` bridging, environment variables (`VISE_ROOT_DIR`, `VISE_LINUX_DISABLE`, `VISE_LINUX_SKIP_TLS_CHECK`), and troubleshooting.

---

## 3. Registering an Overlay Tab (`register_ui`)

Plugins do **not** hook DXGI or DirectX 12 `Present` directly. Instead, VISE exposes a shared, renderer-neutral UI surface gated by the `"overlay"` capability (alternatively, standalone trainers such as [`plugins/vise-menu/`](../plugins/vise-menu/) can render a separate click-through D3D11 overlay window without hooking DX12 at all):

1. Check `api.has_capability("overlay")` during `vise_plugin_init`.
2. Register your tab callback with `api.register_ui(tab_name, callback, user, &ui_handle)`.
3. Unregister the handle with `api.unregister_ui(ui_handle)` inside `VISE_PLUGIN_SHUTDOWN`.

```cpp
#include <vise.hpp>

namespace {

const vise_host_api_v1* g_host = nullptr;
vise_handle_t g_ui{};

void VISE_CALL on_ui(void* user)
{
    vise::Host(static_cast<const vise_host_api_v1*>(user))
        .log(VISE_LOG_INFO, "my-overlay frame");
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK)
        return status;
    if (!info)
        return VISE_ERR_INVALID_ARG;
    if (!api.has_capability("overlay"))
        return VISE_ERR_NOT_SUPPORTED;
    if (g_host != nullptr)
        return VISE_ERR_ALREADY_REGISTERED;
    if (const auto status = vise::fill_info(info, "my-overlay", "0.2.0", "YourName");
        status != VISE_OK)
        return status;

    vise_handle_t handle{};
    if (const auto status = api.register_ui(
            "My Mod", &on_ui, const_cast<vise_host_api_v1*>(host), &handle);
        status != VISE_OK)
        return status;

    g_host = host;
    g_ui = handle;
    api.log(VISE_LOG_INFO, "my-overlay loaded");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (!host || host != g_host)
        return;

    const vise::Host api(host);
    api.unregister_ui(g_ui);
    g_host = nullptr;
    g_ui = {};
}
```

### Testing in `vise_dx12_fixture`

When building VISE on Windows with `-DVISE_BUILD_HOSTS=ON -DVISE_BUILD_PLUGINS=ON`, CMake produces `vise_dx12_fixture.exe`, a standalone Win32 + DirectX 12 test host backed by `Dx12OverlayHost` with `"overlay"` enabled.

- **Test your own UI `.asi` plugin** in a visible 640x360 DX12 window (hardware adapter with automatic WARP fallback):

```powershell
$mod = (Resolve-Path -LiteralPath '.\build\modules\Release\my_overlay.asi').Path
.\build\hosts\dx12-fixture\Release\vise_dx12_fixture.exe --frames 60 $mod
```

  Omit `--frames 60` to keep the window open until you close it. Each rendered frame dispatches your registered `on_ui` callback, and closing the window (or reaching the frame limit) stops the plugin cleanly.

- **Headless WARP smoke check (`--headless`)**: Running `vise_dx12_fixture.exe --headless` with no custom plugin path runs the built-in `ui-fixture.asi` smoke verification (3 active frames + 1 post-shutdown verification frame on DXGI WARP without requiring a GPU or visible window).

---

## 4. Configuring `vise.ini`

When running VISE's in-process runtime (`xinput1_4.dll` + `vise_core.dll` on Windows, or `libvise_core.so` on Linux), place an optional `vise.ini` in the VISE root directory next to the core binary.

- If `vise.ini` is absent, VISE starts cleanly with defaults.
- Supports an optional UTF-8 BOM, an optional `[vise]` section header, and `#` or `;` full-line or inline comments. Maximum file size is `256 KiB`.
- Keys and section names are ASCII case-insensitive. If `vise.ini` contains an unsupported section, unknown key, or out-of-range value, the core logs a warning to `vise.log` and falls back to defaults.

### Configuration Keys

| Key | Default | Valid Values | Purpose |
| :--- | :--- | :--- | :--- |
| `tick_hz` | `60` | Integer in `[1, 240]` | Steady-clock host tick frequency (Hz) when running on the fallback worker loop. Dispatched `dt_seconds` is clamped to `[0.001, 0.25]`. |
| `poll_interval_ms` | `25` | Integer in `[5, 1000]` | Milliseconds between address-space scans (`VirtualQuery` / `/proc/self/maps`) while waiting for a target PE matching `profiles/*.json`. |
| `log_level` | `info` | `trace`, `debug`, `info`, `warn`, `error` | Minimum severity logged for plugin messages in `vise.log` (core lifecycle messages are always logged). |
| `enable_luau_watch` | `true` | `true`, `false`, `1`, `0` | Automatically attaches `vise-luau.asi` directory watching to `<root_dir>\<scripts_dir>` if the plugin and folder are present. |
| `enable_overlay` | `false` | `true`, `false`, `1`, `0` | Opt-in switch for VISE's in-process DX12 Dear ImGui overlay hook (disabled by default for maximum GPU/runner stability; `vise-menu.asi` uses its own click-through D3D11 overlay and works with `enable_overlay = false`). |
| `profiles_dir` | `profiles` | Safe relative subdirectory | Directory under `<root_dir>` containing `*.json` build profiles and `natives*.json` catalogs. |
| `plugins_dir` | `plugins` | Safe relative subdirectory | Directory under `<root_dir>` containing `.asi` (or `.so` on Linux) plugins, loaded in deterministic filename order. |
| `scripts_dir` | `scripts` | Safe relative subdirectory | Directory under `<root_dir>` watched for `.luau` scripts when `enable_luau_watch = true`. |

> [!IMPORTANT]
> Directory keys (`profiles_dir`, `plugins_dir`, `scripts_dir`) must be relative subdirectories under the VISE root. Absolute paths, drive prefixes (`C:`), leading slashes, control characters, and `..` path traversal segments are rejected.

### Example `vise.ini`

```ini
[vise]
tick_hz = 60
poll_interval_ms = 25
log_level = info
enable_luau_watch = true
enable_overlay = false
profiles_dir = profiles
plugins_dir = plugins
scripts_dir = scripts
```

---

## 5. Troubleshooting Load Errors

Offline hosts (`vise-sdk-host.exe`, `vise-offline-demo.exe`, `vise_dx12_fixture.exe`) and `vise_core.dll` share structured plugin load diagnostics (`hosts/offline_plugin.hpp`).

| Diagnostic Pattern | Cause | Fix |
| :--- | :--- | :--- |
| `missing required export 'vise_plugin_init' (export it with VISE_PLUGIN_ENTRY and C linkage)` | The `.asi` does not export an unmangled `vise_plugin_init` symbol. | Define the entry point using `VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)` so it gets `extern "C"` and `__declspec(dllexport)`. |
| `declared incompatible ABI X.Y (host ABI is 1.1; ABI major version must match 1)` | Plugin filled `info->abi_major` with a different major version than the host (`VISE_ABI_MAJOR == 1`). | Rebuild the plugin against headers matching the host's `VISE_ABI_MAJOR` and use `VISE_ABI_MAJOR` (or `vise::fill_info`). |
| `declared incompatible ABI 1.Y (host ABI is 1.1; plugin requires host ABI minor >= Y)` | Plugin requires a newer ABI minor than the host implements. | Upgrade the host, or compile against an older ABI minor header and gate optional features behind `query_capability` / `has_capability`. |
| `rejected host ABI 1.1 (...; vise_plugin_init returned abi_mismatch)` | Your plugin returned `VISE_ERR_ABI_MISMATCH` from `vise_plugin_init` (for example from `api.check()` or `vise_host_compatible()`). | Verify your plugin is built against the right SDK headers and checks `host->abi_major == VISE_ABI_MAJOR`, `host->abi_minor >= VISE_ABI_MINOR`, and `host->size >= sizeof(vise_host_api_v1)`. |
| `declared incompatible vise_plugin_info_v1 size N ... (host requires at least M bytes for ABI 1.1)` | `info->size` was left as `0` or set smaller than `sizeof(vise_plugin_info_v1)`. | Populate `info` using `vise::fill_info(...)` in C++20, or set `info->size = sizeof(*info)` explicitly in C11. |
| `returned invalid metadata in vise_plugin_info_v1 (non-empty string view with null pointer)` | One of `info->name`, `info->version`, or `info->author` has `data == NULL` while `len > 0`. | Pass valid static strings (or `{NULL, 0}` for empty fields) with accurate lengths. |
| `failed to load plugin module '...' (Windows error ...)` | `LoadLibraryExW` failed (architecture mismatch, missing DLL dependency, or bad path). | Confirm you compiled for **x64** (not Win32/x86), ensure runtime dependencies are present (or link `/MT` for standalone distribution), and pass an absolute path to `vise-sdk-host.exe`. |
| `initialization failed (vise_plugin_init returned <status>)` | `vise_plugin_init` returned a non-`VISE_OK` status (such as `not_supported` when `"overlay"` or `"script_tick"` is unavailable). | Check which capability the host exposes (for example, `vise-sdk-host.exe` does not enable `"overlay"`; use `vise_dx12_fixture.exe` for UI plugins) and verify your init error paths. |
