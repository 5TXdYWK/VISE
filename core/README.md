# Offline core

Build with `VISE_BUILD_CORE=ON` and link `vise::offline_core` to use the static
C++ library. `VISE_BUILD_HOSTS=ON` also enables it. The library supplies the
existing VISE 1.0 C ABI through a separate host table for each plugin session.

Give each loaded, trusted plugin a `Core::Plugin` that outlives its callbacks.
The caller supplies the entry function and owns the module. The core and its
sessions belong to a single host thread. Drive lifecycle and dispatch from
that thread, wait for dispatch to return, and stop a session before unloading
its module. Keep the core and any log context alive through session
destruction. Entry points, callbacks and log sinks must return normally.

The core has 16 shared tick slots. Each session can register a given callback
and user pointer pair once. Exhaustion returns `VISE_ERR_OUT_OF_MEMORY`.
Unregister accepts only a current handle from the calling session. A freed
slot advances its generation on reuse. Rejected registrations clear a
supplied output handle.

Each dispatch forwards the caller's delta in registration order. A callback
removed during dispatch is skipped if it has yet to run. A callback added
during dispatch starts on the next tick. Dispatch during initialization, shutdown, or
from another dispatch returns `VISE_ERR_UNAVAILABLE`.

Failed init and incompatible plugin metadata roll back that session's
registrations. `Core::Plugin::start_diagnostic()` records the reason and
reported ABI values from the most recent `start()` attempt without retaining
borrowed plugin pointers. Stop clears the session's callbacks and borrowed metadata
views. The optional shutdown export runs before callback cleanup. When a callback
requests its own session stop through the host, the core finishes shutdown
after that callback returns and skips that session's remaining callbacks.
Keep the session and loaded module alive until dispatch returns. A stopped
session can start again.

The offline host always provides `script_tick` and leaves UI registration
disabled by default. Constructing `Core` with `enable_overlay = true` enables
the opt-in `overlay` capability with 16 shared UI slots (copying tab names up
to 64 bytes), supporting `register_ui`, `unregister_ui`, and
`Core::dispatch_ui()` with the same ordering, cleanup, and deferred-stop rules
as tick dispatch.

## Core internals (`vise::core`)

`vise::offline_core` also provides standalone, dependency-free C++20 utilities:

- **Pattern scanner** (`<vise/pattern_scanner.hpp>`): parses bounded byte
  signatures up to 256 bytes (hex bytes with `?` / `??` wildcards), scans
  read-only byte spans (`scan_pattern`, `scan_all_patterns` with overlap
  support), and resolves signed 32-bit x64 RIP-relative displacements
  (`resolve_rip_relative`) with bounds and overflow checks.
- **Profile parser and PE identity matcher** (`<vise/profile.hpp>`): parses
  and validates `vise.profile.v1` JSON documents (`parse_profile_json`,
  `load_profile_file`) using a bounded built-in JSON parser, extracts machine,
  `TimeDateStamp`, and `SizeOfImage` from PE32/PE32+ image headers
  (`inspect_pe_header`), and compares binary identity against a profile
  (`match_profile`) while keeping identity verification separate from runtime
  integration status.
- **Process image scanner** (`<vise/process_scanner.hpp>`): locates mapped
  PE32/PE32+ images in the current process (`find_mapped_pe_for_profile`) by
  walking committed readable virtual memory regions on Windows with isolated
  SEH header reads and matching `SizeOfImage` and `TimeDateStamp` against a
  parsed profile (returns `std::nullopt` on non-Windows).

## Windows core runtime DLL (`vise_core.dll`)

On Windows with `VISE_BUILD_ADAPTERS=ON` (or `VISE_BUILD_HOSTS=ON` and
`VISE_BUILD_PLUGINS=ON`), CMake builds `vise_core_dll` (`vise_core.dll`) with
the C runtime API declared in `<vise/core_runtime.h>`:

- `vise_core_bootstrap(const wchar_t* root_dir)`: idempotently opens
  `<root_dir>\vise.log`, loads `<root_dir>\profiles\*.json`, and starts a
  background worker thread polling `find_mapped_pe_for_profile` until a loaded
  profile matches a mapped PE image, then loads `<root_dir>\plugins\*.asi` via
  `vise::offline::PluginManager` on that owner thread.
- `vise_core_get_status(vise_core_status_info_t* out_status)`: lock-free
  snapshot of runtime state (`VISE_CORE_STOPPED`,
  `VISE_CORE_WAITING_FOR_IMAGE`, `VISE_CORE_ACTIVE`, `VISE_CORE_FAILED`),
  loaded/failed plugin counts, and matched image base address.
- `vise_core_shutdown(void)`: signals shutdown outside the OS loader lock,
  unloads plugins on the worker thread, joins it cleanly, and closes `vise.log`.

`vise_core.dll` is not installed into the offline Luau CPack package.
