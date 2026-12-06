# `vise-vfs.asi` — Loose-File VFS Override Loader

`vise-vfs.asi` is VISE's runtime loose-file Virtual Filesystem redirection plugin for offline single-player GTA VI (`1.0.2.1`). It lets modders override game data, configs, streaming assets, and `.rpf` files by dropping loose files into a `mods/` folder next to the runner executable — without ever modifying or repacking stock game `.rpf` archives.

## Folder Layout

Place override files under `mods/<mount>/<subpath>` next to your runner executable (`larp.exe`, `vesper.exe`, `victory.exe`):

| Loose File Path | Overrides RAGE Virtual Path |
| :--- | :--- |
| `mods/common/data/handling.meta` | `common:/data/handling.meta` |
| `mods/common/data/levels/americas/dlclist.xml` | `common:/data/levels/americas/dlclist.xml` |
| `mods/platform/data/events.ymt` | `platform:/data/events.ymt` |
| `mods/update/x64/dlcpacks/...` | `update:/x64/dlcpacks/...` |
| `mods/g/common.rpf` | `g:/common.rpf` |

Lookups are case-insensitive and slash-agnostic (`/` and `\` are equivalent). Files placed directly at `mods/<file>` (such as `mods/README.txt`) are ignored. Symlinks and `..` traversal segments are rejected for safety.

## Configuration (`vise-vfs.ini`)

Optional INI placed in the runner directory (or `plugins/vise-vfs.ini`):

```ini
[vfs]
enabled = true
mods_dir = mods
log_redirects = false
log_first_hits = true
allow_rpf_overrides = true
max_files = 65536
```

## In-Game Controls (`vise-menu.asi`)

When `vise-menu.asi` is loaded, `vise-vfs.asi` automatically registers a **VFS Loose-File Loader (`mods/`)** submenu under **Extensions & Custom Menus**:
- **Enable Loose-File Redirection** — toggle `mods/` redirection live without restarting
- **Rescan `mods/` Folder** — hot-reload added or removed files in `mods/`
- **Verbose Redirect Logging** — log every redirected file open to `vise.log`
- **Log VFS Status & Hit Stats** — print active mount count, override count, lookup count, and hit count to `vise.log`

## How It Works (Zero Static Patching)

- Validates the GTA VI `1.0.2.1` (`game_scarlett_master.exe`) PE64 image fingerprint, `rage::fiDevice::GetDevice` thunk prologue (`RVA 0x00968480`), and `rage::fiDeviceLocal::sm_Instance` (`RVA 0x078F5EB0`).
- Pre-indexes `mods/` into an `O(1)` thread-safe hash map so non-overridden files incur zero disk I/O.
- Clones `fiDeviceLocal`'s 81-slot vtable (`RVA 0x062FDAE0`), overriding the 17 path-taking methods (`OpenEx`, `OpenBulk`, `CreateBulk`, `CreateEx`, `Delete`, `Rename`, `MakeDirectory`, `UnmakeDirectory`, `GetDiskFreeSpace`, `GetFileSize`, `GetFileTime`, `SetFileTime`, `FindFileBeginEx`, `FindFileBegin`, `FixRelativeName`, `GetAttributes`, `SetAttributes`) plus `GetDebugName`, while inheriting all 63 handle/async/DirectStorage methods verbatim.
- Cleanly restores the original 16-byte thunk on `VISE_PLUGIN_SHUTDOWN`.

See [`docs/re-deep/rage9-fidevice-vfs-1.0.2.1.md`](../../docs/re-deep/rage9-fidevice-vfs-1.0.2.1.md) for the complete binary reverse-engineering reference.
