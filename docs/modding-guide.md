# Building Mods for VISE

This guide covers writing and testing both **Luau scripts** (`.luau`) and **native plugins** (`.asi` in C++20 or C11) against VISE's public `C ABI 1.1`, invoking natives and typed interfaces, registering renderer-neutral overlay tabs, configuring `vise.ini`, and diagnosing plugin load errors.

For deeper specifications, see the [C ABI Specification](abi.md), [Natives & Interface Invocation (ABI 1.1)](natives-abi-1.1.md), [Luau Plugin Guide](../plugins/luau/README.md), and [Runner Integration Guide](runner-integration.md).

---

## 1. Quickstart with Luau

VISE's first-party Luau runtime (`vise-luau.asi`) runs on the same public C ABI as native `.asi` plugins and lets you iterate on scripts without a C/C++ compiler.

### Live Watch Loop with `vise-offline-demo.exe`

Extract the Windows x64 package (or use your local build output) and launch watch mode against a writable script directory:

```powershell
New-Item -ItemType Directory -Path '.\my-scripts' -Force | Out-Null
Copy-Item -LiteralPath '.\examples\starter\reminder.luau' -Destination '.\my-scripts\reminder.luau'
.\bin\vise-offline-demo.exe --watch '.\my-scripts'
```

You can also copy the repository examples [`scripts/examples/heartbeat.luau`](../scripts/examples/heartbeat.luau) or [`scripts/examples/state_machine.luau`](../scripts/examples/state_machine.luau) into `.\my-scripts`.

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
| `vise.native.resolve` | `vise.native.resolve(name): string?` | Resolves a canonical native name (e.g. `"PLAYER::PLAYER_PED_ID"`) to an uppercase `"0x%016llX"` hex string, or `nil` if unavailable / not found. |
| `vise.native.handle_valid` | `vise.native.handle_valid(handle): boolean` | Returns `true` iff `handle` is a 16-byte raw string with at least one non-zero byte. |
| `vise.native.call` | `vise.native.call(target, sig, ...)` | Invokes a native on the active script tick by `"0x..."` hex hash or canonical name using compact slot signature `"<args>-><rets>"` (`i32`, `u32`, `b`/`bool`, `f32`, `i64`, `u64`, `h`/`handle`, `v3`/`vec3`). Non-`VISE_OK` status raises a contained Luau error catchable with `pcall`. |
| `vise.native.interface_call` | `vise.native.interface_call(type_id, slot, sig, ...)` | Invokes a typed interface virtual-slot method on the active script tick with the same signature marshaling as `vise.native.call`. |
| `vise.input.is_key_down` | `vise.input.is_key_down(vk): boolean` | Checks whether Windows virtual key `vk` (e.g. `0x73` for `F4`) is currently held (`false` when unavailable). |

#### Calling Natives & Checking Hotkeys in Luau

Always gate native calls on `vise.native.available()`, wrap calls in `pcall` inside a tick handler (never at top-level init), and edge-trigger hotkeys with `vise.input.is_key_down(vk)`. See [`scripts/examples/vise_trainer.luau`](../scripts/examples/vise_trainer.luau) for a complete trainer example:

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

The Luau interpreter starts with **no standard OS/IO libraries** (`os`, `io`, `debug`, `require`, `loadfile`, `dofile`, `math`, `string`, `table`, etc. are unavailable). Only the read-only `vise` table (including `vise.native` and `vise.input`), `WAIT`, and safe runtime helpers such as `pcall` are exposed.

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

## 2. Building a Native `.asi` Mod (C++20 & C11)

Native plugins communicate with VISE strictly through the versioned C ABI (`sdk/include/vise.h`, currently **ABI 1.1**, strictly backward compatible with ABI 1.0 plugins). No C++ runtime objects, STL types, or exceptions cross the module boundary.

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

- `vise::sdk_cpp` — C++20 header wrapper (`<vise.hpp>`, includes `<vise.h>`)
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

### C++20 Plugin Entry & Shutdown

Every `.asi` must export `vise_plugin_init` via `VISE_PLUGIN_ENTRY` and should export `vise_plugin_shutdown` via `VISE_PLUGIN_SHUTDOWN`:

```cpp
#include <vise.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};

void VISE_CALL on_tick(void* /*user*/, double dt_seconds)
{
    if (dt_seconds > 0.0)
        g_host.log(VISE_LOG_INFO, "my-mod tick");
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
    if (const auto status = vise::fill_info(info, "my-mod", "0.1.0", "YourName");
        status != VISE_OK)
        return status;
    if (const auto status = api.register_tick(&on_tick, nullptr, &g_tick);
        status != VISE_OK)
        return status;

    g_host = api;
    g_host.log(VISE_LOG_INFO, "my-mod loaded");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (g_host.get() != host)
        return;
    if (g_host.unregister_tick(g_tick) == VISE_OK)
        g_host.log(VISE_LOG_INFO, "my-mod shutdown");
    g_host = vise::Host(nullptr);
    g_tick = {};
}
```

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
        str_view("my-mod-c"), str_view("0.1.0"), str_view("YourName")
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

#### Invoking Natives from C++20 (`vise::NativeCall`)

In ABI 1.1 (`VISE_ABI_MINOR == 1`), plugins can resolve native names during `vise_plugin_init` and invoke natives or typed interfaces during a `register_tick` callback using `vise::NativeCall` (`<vise.hpp>`). Native calls are strictly restricted to the active script tick — calling `invoke_native` or `invoke_interface` during init, overlay UI dispatch, or shutdown returns `VISE_ERR_UNAVAILABLE`.

```cpp
#include <vise.hpp>

namespace {

vise::Host g_host(nullptr);
vise_handle_t g_tick{};
uint64_t g_player_ped_id = 0;
uint64_t g_get_entity_coords = 0;

void VISE_CALL on_tick(void* /*user*/, double /*dt_seconds*/)
{
    if (!g_host.has_natives() || g_player_ped_id == 0 || g_get_entity_coords == 0)
        return;

    vise::NativeCall ped_call{};
    if (g_host.invoke_native(g_player_ped_id, ped_call) != VISE_OK)
        return;

    const vise::NativeHandle ped = ped_call.return_handle();
    if (!ped.valid())
        return;

    vise::NativeCall coords_call{};
    coords_call.push_handle(ped);
    coords_call.push_bool(true);
    if (g_host.invoke_native(g_get_entity_coords, coords_call) == VISE_OK) {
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
    if (const auto status = vise::fill_info(info, "native-probe", "0.1.0", "YourName");
        status != VISE_OK)
        return status;
    if (api.has_natives()) {
        api.resolve_native_name("PLAYER::PLAYER_PED_ID", &g_player_ped_id);
        api.resolve_native_name("ENTITY::GET_ENTITY_COORDS", &g_get_entity_coords);
    }
    if (const auto status = api.register_tick(&on_tick, nullptr, &g_tick); status != VISE_OK)
        return status;

    g_host = api;
    return VISE_OK;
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

---

## 3. Registering an Overlay Tab (`register_ui`)

Plugins do **not** hook DXGI or DirectX 12 `Present` directly. Instead, VISE exposes a shared, renderer-neutral UI surface gated by the `"overlay"` capability:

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
    if (const auto status = vise::fill_info(info, "my-overlay", "0.1.0", "YourName");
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

When running VISE's in-process runtime (`xinput1_4.dll` + `vise_core.dll`), place an optional `vise.ini` in the VISE root directory next to `vise_core.dll`.

- If `vise.ini` is absent, VISE starts cleanly with defaults.
- Supports an optional UTF-8 BOM, an optional `[vise]` section header, and `#` or `;` full-line or inline comments. Maximum file size is `256 KiB`.
- Keys and section names are ASCII case-insensitive. If `vise.ini` contains an unsupported section, unknown key, or out-of-range value, `vise_core.dll` logs a warning to `vise.log` and falls back to defaults.

### Configuration Keys

| Key | Default | Valid Values | Purpose |
| :--- | :--- | :--- | :--- |
| `tick_hz` | `60` | Integer in `[1, 240]` | Steady-clock host tick frequency (Hz) driven by `vise_core.dll`. Dispatched `dt_seconds` is clamped to `[0.001, 0.25]`. |
| `poll_interval_ms` | `25` | Integer in `[5, 1000]` | Milliseconds between `VirtualQuery` address-space scans while waiting for a target PE matching `profiles/*.json`. |
| `log_level` | `info` | `trace`, `debug`, `info`, `warn`, `error` | Minimum severity logged for plugin messages in `vise.log` (core lifecycle messages are always logged). |
| `enable_luau_watch` | `true` | `true`, `false`, `1`, `0` | Automatically attaches `vise-luau.asi` directory watching to `<root_dir>\<scripts_dir>` if the plugin and folder are present. |
| `profiles_dir` | `profiles` | Safe relative subdirectory | Directory under `<root_dir>` containing `*.json` build profiles. |
| `plugins_dir` | `plugins` | Safe relative subdirectory | Directory under `<root_dir>` containing `.asi` plugins (loaded in deterministic filename order). |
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
