# adapters

Thin shims that get `core.dll` into the process. Two paths are planned:

- A proxy DLL (`dinput8.dll` preferred, with `xinput1_4.dll` / `version.dll` as fallbacks) that forwards real exports through dynamic stubs and then loads core.
- A runner `mods/` adapter, if a given runner offers that folder.

Neither ships until a runner's import table and load order are actually checked. Do not load plugins from `DllMain`; the shim's only job is to start core.
