# Offline smoke host

`vise_offline_smoke` supplies the current C ABI to the built-in `hello.asi`
fixture. It verifies that the plugin rejects a mismatched ABI, initializes,
registers and runs one tick, and that the host invalidates the tick handle on
unregister. It takes the fixture's absolute path from CTest. It does not search
for plugins, load the game or runner, or implement the production core.

On Windows (Visual Studio 2022 x64 developer tools and CMake 3.24+):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVISE_BUILD_HOSTS=ON -DVISE_BUILD_PLUGINS=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

On Linux:

```sh
cmake -S . -B build -DVISE_BUILD_HOSTS=ON -DVISE_BUILD_PLUGINS=ON
cmake --build build
ctest --test-dir build --output-on-failure --no-tests=error
```

A Linux run exercises the same SDK and smoke assertions using a Linux shared
module named `hello.asi`; it does not verify native Windows loading. The host
does not sandbox native code. Run it only with the example fixture you built.
