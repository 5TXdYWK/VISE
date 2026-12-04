# gta6master — VISE `.asi` Plugin Port

A standalone **VISE ABI 1.1** `.asi` trainer plugin (`gta6master.asi`) ported from **[oakboat/gta6master](https://github.com/oakboat/gta6master)** (MIT License).

## Attribution & License

- **Upstream Project:** `oakboat/gta6master` — Copyright (c) 2026 gta6master contributors
- **License:** MIT License (full upstream license preserved verbatim in [licenses/gta6master-MIT.txt](../../licenses/gta6master-MIT.txt))
- **Dear ImGui:** MIT License

All core trainer logic, catalogs, and translations originate from the `oakboat/gta6master` contributors.

## How This Port Runs on VISE

Rather than injecting a standalone loader, installing its own MinHook script-thread detour, or embedding Lua 5.4, this port runs purely on **VISE's public C ABI 1.1**:

- **Entry & Shutdown:** Exports `vise_plugin_init` (`VISE_PLUGIN_ENTRY`) and `vise_plugin_shutdown` (`VISE_PLUGIN_SHUTDOWN`).
- **Script-Thread Tick:** Verifies the `script_tick` capability and registers a tick callback via `host->register_tick` to drain queued trainer actions and update active toggles directly on VISE's hooked GTA VI script thread.
- **Native Bridge:** Routes `native_invoker::invoke<Return>(hash, ...)` through `vise_native_ctx_v1` (32 argument slots, 4 return slots) and `host->invoke_native`.
- **Image Base Discovery:** Queries `vise_core.dll`'s `vise_core_get_status` when present, falling back to mapped PE validation if needed.
- **Offline-Safe Lifecycle:** Starts the separate D3D11 + Dear ImGui **Vice Dusk** interaction menu overlay thread only when `host.has_natives()` is true, so offline test hosts (`vise-sdk-host`, CTest harnesses) load, tick, and unload cleanly without opening a window.
- **Scripting:** Embedded Lua 5.4 is omitted because VISE provides first-party Luau scripting via `vise-luau.asi` (`scripts/`).

## Included Features

- **Player:** Health/stamina/armour restoration, invincibility, fast run, no gravity, NoClip, no ragdoll, invisibility, infinite breath, no grab, damage proofs, wanted level / never wanted, ped spawner, cash controls.
- **Attributes & Progress:** Lucia / Jason health, stamina, melee, focus ranks, criminal record, and relationship points.
- **Vehicles:** 329-vehicle searchable & categorized spawner + runtime catalog refresh, repair / auto-repair, tracker removal, unlock & warp into nearest, boost, engine/doors/lights/hazards/extras controls, bulletproof tyres, vehicle invincibility, nitro, and a sleek **Vice Dusk** speedometer HUD overlay.
- **Weapons:** Categorized & searchable weapon spawner, equip, ammo refill, infinite ammo clip.
- **Map & World:** Waypoint teleport with undo, persistent saved locations, game clock hold/pause/speed, time scale, and weather overrides.
- **UI & i18n:** Classic GTA Interaction Menu / **Vice Dusk** themed D3D11 Dear ImGui window (`Insert` / `F5`), configurable hotkeys, and English / Simplified Chinese (`i18n`) support.

## Building

Enable plugins when configuring VISE on Windows x64 (`VISE_BUILD_GTA6MASTER_PLUGIN` defaults to `ON` on Windows when `VISE_BUILD_PLUGINS=ON`):

```powershell
cmake -S . -B <build-dir> -DVISE_BUILD_PLUGINS=ON -DVISE_BUILD_HOSTS=ON
cmake --build <build-dir> --config Release --target gta6master_asi
```

Drop the resulting `gta6master.asi` into your VISE `plugins/` directory.
