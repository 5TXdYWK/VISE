# VISE

*VI Script Extender - an open C/C++ (`.asi`) and Luau modding framework for GTA VI.*

Early development. The current build provides the SDK, the versioned C ABI, and an offline core with a fixture host. The in-game target is GTA VI build `1.0.2.1`, offline single-player, once runner integration is verified.

## Why VISE

VISE does not patch the game executable and does not ship a compatibility layer. Those problems belong to other projects. This one is a drop-in script loader:

- A small proxy DLL (or a runner `mods/` adapter, once a runner is verified) loads `core.dll`. The game binary stays untouched.
- Native plugins are ordinary `.asi` modules against a stable, versioned C ABI. MSVC, Clang, or anything else that can export a C function will do.
- Luau is a first-party plugin on that same ABI, with file-watch hot-reload. A broken script should log and unload, not take the process with it.
- Build-specific data lives in `profiles/*.json`, not hardcoded into the core. Updating a profile should not mean rebuilding every mod.
- One shared DX12 / ImGui overlay. Plugins register UI; they do not hook `Present` themselves.

## What a mod looks like

Luau, dropped into `scripts/`:

```lua
vise.log("info", "hello from luau")

vise.on_tick(function(dt)
    -- called once per script-thread tick
end)

vise.wait(1000)
vise.log("info", "one second later")
```

C++, compiled as an `.asi`:

```cpp
#include <vise.hpp>

static void on_tick(void *, double) {}

extern "C" VISE_PLUGIN_EXPORT vise_status_t VISE_CALL
vise_plugin_init(const vise_host_api_v1 *host, vise_plugin_info_v1 *info)
{
    vise::fill_info(info, "hello-asi", "0.1.0", "example");

    vise::Host api(host);
    api.log(VISE_LOG_INFO, "hello-asi loaded");

    vise_handle_t tick{};
    return api.register_tick(&on_tick, nullptr, &tick);
}
```

## Repository layout

```
sdk/include/        public C ABI (vise.h) and C++ wrapper (vise.hpp)
profiles/           per-build JSON profiles and the schema
core/               standalone offline lifecycle and tick dispatch
hosts/              offline test host
adapters/           proxy DLL and runner adapters
plugins/hello-asi/  example native plugin
plugins/luau/       first-party Luau runtime
scripts/examples/   example Luau scripts
docs/               architecture and ABI notes
```

`adapters/` and `plugins/luau/` are stubs. The offline smoke host exercises the SDK and the standalone core with first-party fixtures.

## Roadmap

1. **Test host & core** - an offline host that exercises the C ABI, logging, and tick registration without the game.
2. **`.asi` loader** - load `plugins/*.asi`, negotiate ABI versions, isolate init failures.
3. **Luau runtime & hot-reload** - first-party plugin, `on_tick` / `wait`, file-watch reload, isolated script errors.
4. **Shared DX12 overlay & starter mods** - one `Present` hook, a menu API, a handful of small example mods.
5. **Verified runner integration** - confirm how the target runner maps the game image and which proxy name it actually imports, then ship the adapter.

## Building

Windows, MSVC, CMake 3.24 or newer:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVISE_BUILD_PLUGINS=ON
cmake --build build --config Release
```

The SDK is header-only. `VISE_BUILD_PLUGINS` compiles `hello-asi`. `VISE_BUILD_CORE` builds the static offline core. To exercise the built-in plugin, build with both `VISE_BUILD_HOSTS=ON` and `VISE_BUILD_PLUGINS=ON` and run CTest. See [offline smoke host](hosts/README.md).

## Legal

VISE is for offline, single-player use. This repository does not include game files, dumps, keys, or a compatibility layer. You need your own legal copy of the game.

MIT license. See [LICENSE](LICENSE).
