# C ABI

The public interface is `sdk/include/vise.h`. `vise.hpp` is a header-only C++20 wrapper over the same types. Nothing in the wrapper crosses a DLL boundary as a C++ object: no STL containers, no exceptions, no vtables of our own.

Current version: **1.0** (`VISE_ABI_MAJOR` / `VISE_ABI_MINOR`). The CMake SDK package version follows the project release. See the [offline release checklist](offline-release-checklist.md) for the package and export checks.

## Versioning

- `abi_major` must match on both sides. A mismatch is `VISE_ERR_ABI_MISMATCH`.
- Fields are only appended. A host is compatible with a plugin if `host.abi_minor >= plugin.abi_minor` and `host.size >= sizeof(vise_host_api_v1)` as the plugin was compiled.
- A newer plugin on an older host is rejected. The other way around is fine.

Both `vise_host_api_v1` and `vise_plugin_info_v1` start with `size`, then the two ABI integers. Always set `size` to `sizeof` the struct you are filling. `vise_host_compatible()` in the header is the check plugins should run before calling anything else.

## Entry point

Every `.asi` exports:

```c
vise_status_t vise_plugin_init(const vise_host_api_v1 *host,
                               vise_plugin_info_v1 *info);
```

The `name`, `version`, and `author` views written into `info` must stay valid for as long as the module is loaded — string literals are the easy way. The host may copy them, but plugins should not assume it does.
The offline host rejects a metadata view with a null pointer and nonzero length
and runs the optional shutdown after a successful init.

A plugin may export `vise_plugin_shutdown` with the
`VISE_PLUGIN_SHUTDOWN` macro. A cooperating host calls it exactly once when
an init that returned `VISE_OK` is retired, including when its metadata is
rejected. The host passes the original table and keeps the module loaded
through shutdown. Dispatch is paused. The callback can log and unregister
but cannot register new ticks. A failed init must release any resources it
owns before returning.

On Windows the calling convention is `__cdecl`. On x64 that is the platform default, so MSVC and Clang agree. Use `VISE_PLUGIN_EXPORT` (or the `VISE_PLUGIN_ENTRY` macro) so the function actually shows up in the export table.

## Strings and handles

`vise_str_view_t` is a borrowed `{data, len}` pair. It is not null-terminated by contract, though passing a C string with `len = strlen(s)` is fine. Unless a function says otherwise, the buffer only needs to live for the duration of the call.

`vise_handle_t` is `{id, generation}`. `id == 0` is never a valid object. Unregistering a stale handle (freed, or reused with a new generation) returns `VISE_ERR_NOT_FOUND`. Do not invent handles on the plugin side.

## Host API

`log`, `register_tick` / `unregister_tick`, `query_capability`, and `register_ui` / `unregister_ui` are the 1.0 surface. Tick callbacks run on the script thread once that hook exists; until then the offline host will drive them itself. `query_capability` is how a plugin asks whether `"overlay"`, `"script_tick"`, or later `"natives"` is actually live — unknown names come back as not present, not as an error.

`ctx` is an opaque host pointer. Pass it back as the first argument of every function in the vtable. The C++ `vise::Host` wrapper does this for you. The host table and its context stay valid through plugin shutdown and until all registered callbacks have been cleared.

## What does not belong here

Raw pointers into the game image, native context structs, and engine types stay behind the host. When natives land they will show up as explicit functions on a later minor, not as "here is a `void *` into the binary."
