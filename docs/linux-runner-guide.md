# Linux Compatibility Runner Guide (`LD_PRELOAD`)

This guide explains how to build and run VISE's native Linux `LD_PRELOAD` runtime adapter (`libvise_core.so`) with Linux x86_64 Xbox Series compatibility runners such as `xmem` or Linux Vesper.

VISE is MIT-licensed and never patches or redistributes runner binaries or title assets. `libvise_core.so` attaches cleanly at process startup via the dynamic linker, discovers the mapped PE64 title image through `/proc/self/maps`, enumerates embedded `.pdata` native handlers, and hosts native ABI 1.1 plugins (`plugins/*.so`).

---

## 1. Architecture Overview (Linux vs Windows)

| Component | Windows (`xinput1_4.dll` + `vise_core.dll`) | Linux (`libvise_core.so` via `LD_PRELOAD`) |
| --- | --- | --- |
| Entry point | `xinput1_4.dll` proxy -> `vise_core_bootstrap` | `__attribute__((constructor))` / `__attribute__((destructor))` |
| Process image discovery | `VirtualQuery` (`MEM_COMMIT` + executable `.text` verification) | `/proc/self/maps` parser (`r-xp` / `rwxp` verification, rejecting `rw-p` heap copies) |
| Safe memory probing | Isolated SEH (`__try` / `__except`) | `process_vm_readv(getpid(), ...)` + chaining POSIX signal guard |
| `.pdata` native discovery | `IMAGE_DIRECTORY_ENTRY_EXCEPTION` via `<windows.h>` | Portable C++20 PE64 `.pdata` parser (`linux_pdata_scanner.{hpp,cpp}`) |
| Inline script-thread hook | `VirtualAlloc` + `VirtualProtect` | W^X `mmap` near-RIP trampoline + `mprotect` (`LinuxInlineHook`) |
| Calling convention bridge | Native Win64 ABI | `__attribute__((ms_abi))` <-> System V AMD64 ABI |
| Title TLS thread probe | `__readgsqword(0x58)` -> `slot0 + 0x1454` | `arch_prctl(ARCH_GET_GS)` -> `[gs_base + 0x58][0] + 0x1454` |
| Plugin loading | `LoadLibraryExW` (`plugins/*.asi`) | `dlopen(..., RTLD_NOW \| RTLD_LOCAL)` (`plugins/*.so`) |
| Luau scripting plugin | `plugins/vise-luau.asi` (`scripts/*.luau`) | `plugins/libvise-luau.so` (`scripts/*.luau`) |

### Boot Lifecycle on Linux

```text
LD_PRELOAD=./libvise_core.so ./xmem ...
  └─ ld-linux-x86-64.so.2 runs vise_linux_preload_init() constructor
       ├─ Resolves VISE root directory (VISE_ROOT_DIR or dladdr() directory of libvise_core.so)
       ├─ Opens <root>/vise.log and parses optional <root>/vise.ini
       ├─ Loads <root>/profiles/*.json (build profiles + natives*.json catalogs)
       └─ Spawns background bootstrap thread:
            ├─ Polls /proc/self/maps until target PE64 image matches
            │    (SizeOfImage, COFF TimeDateStamp, executable code region, script_tick prologue)
            ├─ Verifies named native RVAs and discovers all ~6,805 .pdata natives
            ├─ Attaches ABI 1.1 NativeRegistry ({ args, result, arg_count, pad } via ms_abi)
            ├─ Loads <root>/plugins/*.so in lexicographical order via dlopen
            ├─ Discovers optional vise_luau_watch_directory via dlsym and watches <root>/scripts/
            ├─ Installs script-thread inline detour at RVA 0x03DE2550 (or steady-clock fallback)
            └─ Cleanly drains, unhooks, dlcloses plugins, and flushes vise.log in destructor
```

---

## 2. Directory Layout

Place `libvise_core.so` alongside your VISE runtime assets (or point `VISE_ROOT_DIR` at the folder):

```text
<vise-root>/
├── libvise_core.so             # Native Linux LD_PRELOAD core runtime
├── vise.ini                    # Optional runtime config (tick_hz, log_level, poll_interval_ms, enable_luau_watch, scripts_dir)
├── vise.log                    # Created at runtime by libvise_core.so
├── profiles/
│   ├── 1.0.2.1.json            # Title PE64 identity + 0x03DE2550 script_tick hook descriptor
│   └── natives.1.0.2.1.json    # Optional named native catalog (natives*.json)
├── plugins/
│   ├── libvise-luau.so         # First-party Luau hot-reload scripting plugin (optional)
│   └── my_plugin.so            # Native Linux VISE ABI 1.1 plugins exporting vise_plugin_init
└── scripts/
    └── my_mod.luau             # Hot-reloadable Luau scripts watched automatically by libvise-luau.so
```

---

## 3. Building on Linux

### Prerequisites

- Linux x86_64 with GCC 11+ or Clang 14+ (C++20 required)
- CMake 3.24+ and Ninja (or Make)

### Configure & Build

```bash
cmake -S . -B build-linux \
  -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DVISE_BUILD_CORE=ON \
  -DVISE_BUILD_ADAPTERS=ON \
  -DVISE_BUILD_HOSTS=ON \
  -DVISE_BUILD_PLUGINS=OFF \
  -DVISE_BUILD_LUAU_PLUGIN=ON \
  -DVISE_BUILD_LUAU_TESTS=ON \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON

cmake --build build-linux
ctest --test-dir build-linux --output-on-failure
```

Artifacts produced:
- `build-linux/adapters/linux_preload/libvise_core.so` — the `LD_PRELOAD` runtime shared library
- `build-linux/plugins/luau/libvise-luau.so` — the native Linux first-party Luau scripting plugin (`vise_plugin_init`, `vise_luau_watch_directory`, etc.)
- `build-linux/adapters/linux_preload/vise_linux_portability_tests` — CTest unit suite (`vise.adapter.linux_portability`) verifying `/proc/self/maps` parsing, `rw-p` heap rejection, PE64 `.pdata` scanning, GTA VI short/near `js` hash extraction, and near-RIP detour encoding
- `build-linux/hosts/test-host/luau/vise_offline_luau` — CTest suite (`vise.offline.luau_*`) verifying Luau sandboxing, coroutine `WAIT()` scheduling, hot-reload directory watching, ABI 1.1 native marshaling, and UI bridge lifecycle

> **Note:** The portable library (`vise_linux_preload_portable`) and `vise.adapter.linux_portability` test suite also build and run on Windows x64 so regressions are caught on both platforms.

### Packaging the Linux Runner Bundle

To package a self-contained drop-in tarball from your Linux Release build directory, run `scripts/package-linux-bundle.sh`:

```bash
./scripts/package-linux-bundle.sh --build-dir build-linux --out-dir build-linux/dist
```

This creates `build-linux/dist/VISE-Linux-Runner-Bundle-<version>-linux-x64.tar.gz` containing `libvise_core.so`, `plugins/libvise-luau.so`, `plugins/hello.so` (if `hello-asi` was built with `-DVISE_BUILD_PLUGINS=ON`), `profiles/1.0.2.1.json`, `profiles/natives.1.0.2.1.json`, `scripts/lib/vise_helpers.luau`, `scripts/examples/*.luau`, a default `vise.ini`, this guide as `README.md`, `LICENSE`, and `SHA256SUMS.txt`.

Optional flags:
- `--version <ver>` — override the version embedded in the archive filename (defaults to `CMakeLists.txt`; a leading `v` is stripped).
- `--no-luau` — omit `plugins/libvise-luau.so`.
- `--no-hello` — omit optional `plugins/hello.so` even if built.

The packager verifies ELF64 x86-64 shared-object headers via `readelf`/`file`, checks the extracted archive inventory, and validates `SHA256SUMS.txt` and the final archive SHA-256 before finishing. To verify an extracted bundle on a target machine:

```bash
tar -xzf VISE-Linux-Runner-Bundle-0.1.0-linux-x64.tar.gz
cd VISE-Linux-Runner-Bundle-0.1.0-linux-x64
sha256sum -c SHA256SUMS.txt
```

---

## 4. Launching With `LD_PRELOAD`

Run the compatibility runner with `LD_PRELOAD` pointing to `libvise_core.so`:

```bash
LD_PRELOAD=./libvise_core.so ./xmem --game /path/to/game_scarlett_master.exe
```

If `libvise_core.so` is located outside the current directory or you keep `profiles/` and `plugins/` in a separate directory, pass an absolute path and `VISE_ROOT_DIR`:

```bash
VISE_ROOT_DIR=/opt/vise \
LD_PRELOAD=/opt/vise/libvise_core.so \
./xmem --game /path/to/game_scarlett_master.exe
```

### Environment Variables

| Variable | Default | Purpose |
| --- | --- | --- |
| `VISE_ROOT_DIR` | Directory of `libvise_core.so` (via `dladdr`) | Root directory for `vise.ini`, `vise.log`, `profiles/`, `plugins/`, and `scripts/` |
| `VISE_LINUX_DISABLE` | unset (`0`) | Set to `1` to keep `libvise_core.so` dormant (useful when wrapping shell launchers that spawn helper processes before `xmem`) |
| `VISE_LINUX_SKIP_TLS_CHECK` | unset (`0`) | Set to `1` to bypass the `ARCH_GET_GS` / TEB `[gs:0x58][0]+0x1454` script-thread probe on experimental runners with custom TLS layouts |

---

## 5. Running Hot-Reloadable Luau Scripts (`scripts/*.luau`)

You can write and hot-reload `.luau` mods natively on Linux `xmem` without compiling C++ plugins:

1. Copy `build-linux/plugins/luau/libvise-luau.so` into `<vise-root>/plugins/libvise-luau.so`.
2. Create `<vise-root>/scripts/` and copy one or more `.luau` files into it (for example `scripts/examples/vise_trainer.luau` or `scripts/examples/heartbeat.luau`).
3. Ensure `enable_luau_watch` is enabled in `<vise-root>/vise.ini` (it defaults to `true`, and `scripts_dir` defaults to `scripts`):

```ini
[vise]
enable_luau_watch = true
scripts_dir = scripts
```

When `libvise_core.so` matches the title image and loads `plugins/*.so`, it automatically probes loaded plugins with `dlsym(..., "vise_luau_watch_directory")` and binds `<vise-root>/<scripts_dir>` to `libvise-luau.so`. Confirm it in `vise.log`:

```text
[INFO] loaded plugin 'libvise-luau.so'
[INFO] luau directory watch active: '/opt/vise/scripts'
```

### Hot-Reload & Linux Notes

- **Live edits:** Save changes to any direct regular `.luau` file in `<vise-root>/scripts/` while `xmem` is running. `libvise-luau.so` polls the directory on the host tick and commits changes once two consecutive snapshots (250 ms apart) match.
- **Fault tolerance:** Syntax errors, init errors, and execution/memory budget violations reject the edit and keep the previous working VM running.
- **Linux input API:** `vise.input.is_key_down(vk)` safely returns `false` on Linux without linking X11 or Win32 libraries. Use `vise.on_tick`, `WAIT(ms)`, `vise.log`, `vise.joaat`, `vise.native.call`, and `vise.native.interface_call` identically to Windows.
- **Directory constraints:** `<vise-root>/scripts` must be a regular directory (not a symlink) containing direct regular `.luau` files (up to 8 scripts, 64 KiB each).

---

## 6. Writing Linux `.so` Plugins

Linux plugins use the exact same VISE ABI 1.1 header (`<vise.h>` / `<vise.hpp>`) as Windows `.asi` plugins:

```cpp
#include <vise.hpp>

static vise_handle_t g_tick{};

static void VISE_CALL on_tick(void*, double)
{
    // Call ABI 1.1 natives via host->invoke_native(...)
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    if (!vise_host_compatible(host))
        return VISE_ERR_ABI_MISMATCH;

    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    info->name = vise::view("example-linux");
    info->version = vise::view("0.1.0");
    info->author = vise::view("VISE");

    return host->register_tick(host->ctx, &on_tick, nullptr, &g_tick);
}
```

Compile as a standard position-independent shared object:

```bash
g++ -std=c++20 -O2 -shared -fPIC -I sdk/include my_plugin.cpp -o plugins/my_plugin.so
```

---

## 7. Troubleshooting

- **`vise.log` stays in `WAITING_FOR_IMAGE`:**
  Check that `profiles/1.0.2.1.json` is present under `<root>/profiles/` and that the runner has mapped `game_scarlett_master.exe` with executable (`r-xp` or `rwxp`) permissions on its code section. `proc_maps_parser` intentionally ignores non-executable `rw-p` staging/heap buffers.
- **Script-thread hook logs `script-thread inline hook skipped`:**
  Verify the runner does not enforce strict SELinux/W^X denial on `mprotect(PROT_READ|PROT_WRITE|PROT_EXEC)` or patch the `0x03DE2550` prologue before VISE attaches. VISE automatically falls back to its worker tick loop when the hook is skipped.
- **Native calls return `unavailable` (`VISE_ERR_UNAVAILABLE`):**
  Native calls must execute on the title's script thread (inside your tick callback when the `0x03DE2550` detour is active). If your runner emulates Xbox TLS without setting `%gs` via `arch_prctl(ARCH_SET_GS)`, test with `VISE_LINUX_SKIP_TLS_CHECK=1`.
- **Child processes spawned by wrapper scripts:**
  If you invoke `xmem` through a shell script, apply `LD_PRELOAD` directly on the `exec ./xmem` command rather than exporting it globally so intermediate utilities (`bash`, `python`, etc.) do not load `libvise_core.so`.
