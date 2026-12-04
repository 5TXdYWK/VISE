# Offline Luau plugin

Enable `VISE_BUILD_LUAU_PLUGIN=ON` to build `vise-luau.asi`, or enable
`VISE_BUILD_LUAU_TESTS=ON` with the offline host and CTest to exercise it.
The plugin links the hash-pinned Luau compiler and interpreter.

A cooperating host calls the public VISE init and shutdown exports. One
session can run per loaded module. Use the optional `vise_luau_queue_source`
export, declared in `include/vise_luau.h`, to send the latest UTF-8 edit to
the plugin on the host thread. The next tick compiles the edit, runs init in
a candidate VM, and commits it after successful init. Failed initialization
keeps the active VM and timers intact. Successful replacement or shutdown
releases the previous VM, including any suspended handlers.

Scripts can call `vise.log(message)` and register up to eight handlers with
`vise.on_tick(function(dt_seconds) ... end)` during initialization. The
host invokes ready handlers in registration order. `vise.wait(ms)` and
`WAIT(ms)` suspend the current handler for 0 to 60,000 milliseconds of
positive host tick time. Each handler runs at most once per host tick.
`WAIT(0)` resumes on the following tick. A handler error retires that
handler and its timer while other handlers continue.

Each interpreter has a 1 MiB allocator quota and a budget of 20,000 VM
safepoints per init or resume. Source is capped at 64 KiB. Log output is
bounded to 16 lines of 256 bytes per script tick and 16 buffered init lines.
The VM starts with only the documented bindings. The safepoint budget
covers interpreted execution. The C++ compiler uses the source size limit.
