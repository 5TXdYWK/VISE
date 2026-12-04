# VISE C++20 Native Mod Template (`cpp_native_mod.asi`)

A standalone, zero-dependency **C++20 `.asi` plugin template** using VISE's header-only C ABI 1.1 wrapper (`<vise.hpp>`) and compile-time GTA VI `1.0.2.1` native hash catalog (`<vise_natives.hpp>`).

## What It Demonstrates

- **ABI 1.1 handshake & clean lifecycle** via `vise::Host`, `vise::fill_info`, `VISE_PLUGIN_ENTRY` (`vise_plugin_init`), and `VISE_PLUGIN_SHUTDOWN` (`vise_plugin_shutdown`).
- **Typed native invocation** using `vise::NativeCall` and compile-time `vise::natives::*` constants:
  - `vise::natives::PLAYER::GET_PLAYER_PED` (`i32 -> handle`)
  - `vise::natives::ENTITY::GET_ENTITY_COORDS` (`handle, bool -> Vec3`)
  - `vise::natives::CLOCK::GET_CLOCK_HOURS` / `CLOCK::GET_CLOCK_MINUTES` (`-> i32`)
  - `vise::natives::CLOCK::SET_CLOCK_TIME` (`i32, i32, i32, bool -> void`)
- **Graceful offline mode**: runs cleanly inside `vise-sdk-host.exe` when the `"natives"` capability is inactive.
- **Strict warning hygiene**: compiles cleanly with `/W4 /WX` (MSVC) and `-Wall -Wextra -Wpedantic -Werror` (Clang/GCC), with no static `user32.dll` dependency.

### Hotkeys (Live Runtime)

| Key | Action |
| :--- | :--- |
| `F4` | Log live game clock and player coordinates |
| `F8` | Snap game clock to `18:30` (Golden Hour) |

---

## Build Instructions (Windows x64)

### Option A: Build directly against this repository's `sdk/include`

```powershell
cmake -S examples/cpp-native-mod -B build/cpp-native-mod -G "Visual Studio 17 2022" -A x64
cmake --build build/cpp-native-mod --config Release
```

The built plugin is emitted to:
`build/cpp-native-mod/modules/Release/cpp_native_mod.asi`

### Option B: Build against an installed VISE SDK or release kit

Copy `examples/cpp-native-mod/` anywhere on disk and point `CMAKE_PREFIX_PATH` at your installed SDK prefix (or pass `-DVISE_SDK_INCLUDE_DIR=C:/path/to/sdk/include`):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=C:\path\to\VISE-SDK"
cmake --build build --config Release
```

---

## Offline Verification

### 1. Test lifecycle & tick registration with `vise-sdk-host.exe`

```powershell
$asi = (Resolve-Path .\build\cpp-native-mod\modules\Release\cpp_native_mod.asi).Path
.\build\luau-x64\hosts\offline-demo\Release\vise-sdk-host.exe $asi
```

Expected output confirms `vise_plugin_init`, offline tick dispatch, and `vise_plugin_shutdown` with clean exit code `0`.

### 2. Verify exported ABI symbols (`dumpbin /exports`)

```powershell
dumpbin /exports .\build\cpp-native-mod\modules\Release\cpp_native_mod.asi
```

Confirm both `vise_plugin_init` and `vise_plugin_shutdown` appear as unmangled C exports.

---

## Calling Additional Natives (Including Pointer Out-Params)

All 6,829 binary-verified `1.0.2.1` native hashes live in `sdk/include/vise_natives.hpp` under `vise::natives::<NAMESPACE>::<NAME>`. Unlike sandboxed Luau scripts, C++20 `.asi` plugins can also pass stack-allocated out-pointers as `uint64_t` slots for natives such as `WEAPON::GET_PED_LAST_WEAPON_IMPACT_COORD`:

```cpp
alignas(16) vise::Vec3 impact{};
vise::NativeCall call{};
call.push_handle(ped);
call.push_u64(reinterpret_cast<std::uintptr_t>(&impact));
if (host.invoke_native(vise::natives::WEAPON::GET_PED_LAST_WEAPON_IMPACT_COORD, call) == VISE_OK &&
    call.return_bool()) {
    // impact.x, impact.y, impact.z now hold the last bullet impact world coordinates.
}
```
