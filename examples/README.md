# VISE `examples/` Reference Suite (`v0.3.2`)

Standalone and suite-buildable reference mods for **GTA VI `1.0.2.1` (Scarlett)** targeting VISE's public ABI `1.1` C++20 SDK (`<vise.hpp>`, `<vise_game.hpp>`) and Luau `v0.3.2` runtime helpers.

## Included Examples

| Directory | Stack | What It Demonstrates |
| :--- | :--- | :--- |
| [`v032-reference-showcase/`](v032-reference-showcase/README.md) | **C++20 + Luau** | Flagship `v0.3.2` showcase: `<vise.hpp>` + `<vise_game.hpp>`, 16-byte aligned ground probes, safe handle/float validation, deterministic shutdown restoration, CTest suite, plus a Luau script using `VISE::_SHOW_HINT`, `Prompt`, `ListMenu`, `ViseHelpers`, and clean unload restoration. |
| [`cpp-native-mod/`](cpp-native-mod/README.md) | **C++20** | Minimal, zero-dependency `.asi` / `.so` native mod template with ABI 1.1 lifecycle, Golden Hour preset, godmode toggle, vehicle repair/wash, and offline host compatibility. |
| [`cpp-telemetry-hud/`](cpp-telemetry-hud/README.md) | **C++20** | Live Leonida telemetry HUD plugin with radian-to-compass math, Jason/Lucia protagonist detection, Leonida region classification, lock-guarded overlay callback (`register_ui`), and CTest unit tests. |

## Build & Verify All Examples (Linux GCC / Clang)

```bash
cmake -S examples -B build-examples -G Ninja \
  -DVISE_BUILD_EXAMPLES=ON \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-examples
ctest --test-dir build-examples --output-on-failure
```

To build with Clang specifically:

```bash
CC=clang CXX=clang++ cmake -S examples -B build-examples-clang -G Ninja \
  -DVISE_BUILD_EXAMPLES=ON \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-examples-clang
ctest --test-dir build-examples-clang --output-on-failure
```

## Validate Luau Examples

```bash
python3 scripts/validate-luau-scripts.py examples/ --strict --check
python3 scripts/check-repo-integrity.py
```
