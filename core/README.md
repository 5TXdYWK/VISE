# core

The runtime DLL. Signature scanner, profile loader, script-thread hook, fiber scheduler, native invoker, and the shared DX12 overlay all live here once they exist.

`DllMain` should stay trivial — kick a bootstrap thread and return. Everything else waits until a build profile matches the mapped game image (or, for the offline host, until the test harness says go).
