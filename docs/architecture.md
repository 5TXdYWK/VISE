# Architecture

VISE is a script loader. It is not a launcher, it does not patch `game_scarlett_master.exe`, and it does not bundle a compatibility layer.

The intended process looks like this:

```
runner.exe
  └─ adapter (proxy DLL, or a runner mods/ load)
       └─ core.dll
            ├─ plugins/*.asi          (native mods, C ABI)
            └─ plugins/luau.asi       (first-party, same ABI)
                 └─ scripts/*.lua
```

`core.dll` owns the things that must exist once in a process: the signature scanner, the per-build profile, the script-thread hook and fiber scheduler, the native invoker, and the DX12 / ImGui overlay. Plugins ask the host for those services; they do not hook `Present` or the script VM themselves.

## Boot

`DllMain` only calls `DisableThreadLibraryCalls` and starts a bootstrap thread. Loading other modules or touching the CRT locks from `DllMain` is a good way to deadlock the process.

The bootstrap thread has to wait until the game image is actually mapped. A proxy DLL is loaded when the runner starts, which is earlier than when `game_scarlett_master.exe` shows up in the address space. Once the image is present, core matches it against `profiles/*.json` (hash, `SizeOfImage`, COFF timestamp), then installs hooks and loads plugins.

Which proxy name the runner will load (`dinput8.dll` is the preferred default) and whether a `mods/` folder is even a path are still unverified. That is what the adapters tree is for. Until a runner is signed off, the offline test host in `hosts/` is the way to exercise the ABI.

## Plugins

Native mods are `.asi` files that export `vise_plugin_init`. The host hands in a size-tagged `vise_host_api_v1` and the plugin fills a `vise_plugin_info_v1`. If the ABI major does not match, or the host is older than the plugin's minor, init fails and the module is unloaded. A plugin that throws or returns an error should not take the rest of the process down.

The Luau runtime is itself an `.asi`. Script authors get `vise.log`, `vise.on_tick`, `vise.wait`, and later a native/UI surface, with file-watch reload and errors contained to the script. Keeping Luau on the public ABI means the SDK is what we ship, not a private side door.

## Profiles

Offsets and handler tables change between builds. They do not belong in C++. A profile JSON identifies the executable and, once integration work lands, will carry the scanner signatures and capability list for that build. `profiles/1.0.2.1.json` currently records identity only — the file hash and PE metadata were checked, the runner path was not.

## Overlay

One swap-chain hook, one ImGui context. Plugins register a tab through `register_ui`. Until that hook exists, `query_capability("overlay")` returns not present and `register_ui` can reasonably return `VISE_ERR_UNAVAILABLE`.
