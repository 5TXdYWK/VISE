# RAGE9 `fiDevice` Virtual Filesystem (`1.0.2.1`)

Binary-verified reverse-engineering reference for GTA VI Xbox Series `1.0.2.1` (`game_scarlett_master.exe`, `SizeOfImage = 0x0B06D000`, `TimeDateStamp = 0x6AF783D4`, `ImageBase = 0x140000000`).

---

## Core VFS Entry Points & Globals

| Symbol | RVA | Notes |
| :--- | :--- | :--- |
| `rage::fiDevice::GetDevice` (thunk) | `0x00968480` | 16-byte thunk (`E9 0B 00 00 00` + 11x `CC`) jumping to `0x00968490`. Target of all 42 direct call sites in `.text`. |
| `rage::fiDevice::GetDevice` (body) | `0x00968490` | Resolves special prefixes (`tcpip:`, `globalroot`, `t:`, `g:`, `R:`) and tail-jumps to `GetDeviceImpl` (`0x028C8EC0`) for virtual mounts (`common:/`, `platform:/`, `update:/`, `dlc*:/`, etc.). |
| `rage::fiDevice::GetDeviceImpl` | `0x028C8EC0` | Locks `0x078F5ED0`, iterates `s_Mounts` (`0x078F5EC8`, count `0x078F5EC4`, stride `0x20`), matches longest prefix, and probes stacked devices from top down via `vtable[+0x168]` (`GetAttributes`). |
| `rage::fiDeviceLocal::sm_Instance` | `0x078F5EB0` | Singleton Win32 local filesystem device (`vtable = 0x062FDAE0`, `GetDebugName = "Local"`). |
| `rage::fiDeviceDirectStorage` (`g:`) | `0x078F5E80` | Game-drive DirectStorage local device (`vtable = 0x062FC550`, `GetDebugName = "DStorage"`). |
| `rage::fiDevice::s_DefaultDevice` | `0x0693A270` | Pointer initialized to `0x1478F5EB0` (`fiDeviceLocal::sm_Instance`). |
| `rage::fiDeviceLocal::FixName` | `0x011348F0` | Normalizes `/` -> `\` via `0x054F8A70` (255-byte UTF-8 buffer) and converts UTF-8 to UTF-16 via `MultiByteToWideChar(CP_UTF8)` before calling `CreateFileW` (`0x06793900`) / `GetFileAttributesW` (`0x06793950`). |

## Verified `fiDevice` Subclass VTables (81 Slots, `0x000..0x280`)

| Class | VTable RVA | `GetDebugName` (`slot 62`, `+0x1F0`) |
| :--- | :--- | :--- |
| `rage::fiDeviceDirectStorage` | `0x062FC550` | `"DStorage"` (`0x028C9450`) |
| `rage::fiDeviceRelative` | `0x062FC810` | `this + 0x10` (`0x04E3BFA0`) |
| `rage::fiDeviceTcpIp` | `0x062FCF00` | `"TcpIp"` (`0x028C6E30`) |
| `rage::fiPackfile` (RPF9) | `0x062FD480` | dynamic archive name (`0x055B2740`, slot 59 returns `9`) |
| `rage::fiDeviceLocal` | `0x062FDAE0` | `"Local"` (`0x028C86F0`) |
| `rage::fiDeviceMemory` | `0x062FDD70` | `"Memory"` (`0x028C7B70`) |
| `rage::fiDeviceCount` | `0x062FE000` | `"Count"` (`0x028C7770`) |
| `rage::fiDeviceGrowBuffer` | `0x062FE290` | `"GrowBuffer"` (`0x028C7560`) |

## `MountEntry` Layout (`0x20` Bytes, `0x078F5EC8`)

- `+0x00`: `const char* prefix`
- `+0x08`: `uint16_t readOnly`
- `+0x0A`: `uint16_t prefixLen`
- `+0x10`: `uint32_t capacity`
- `+0x14`: `int32_t deviceCount` (stacked devices probed top-down via `GetAttributes != -1`)
- `+0x18`: `fiDevice** devices`

## `rage::fiDeviceRelative` Layout (`0x062FC810`)

Verified via `fiDeviceRelative::FixName` (`0x00643C10`):
- `+0x000`: `void** vtable` (`0x062FC810`)
- `+0x008`: `fiDevice* m_Device` (wrapped underlying device)
- `+0x010`: `char m_Name[256]` (destination path prefix)
- `+0x110`: `int32_t m_NameOffset` (mount prefix length stripped from source path)

## `fiDeviceLocal` Path-Taking Virtual Slots (`0x062FDAE0`)

Cross-checked against both `fiDeviceRelative` (`0x062FC810`) and every `fiDeviceLocal` slot invoking `FixName` (`0x011348F0`):

| Slot | Offset | Method | Local RVA | Notes |
| :---: | :---: | :--- | :---: | :--- |
| 01 | `+0x008` | `OpenEx(path, readOnly, share, flags)` | `0x01B98040` | Slot 04 (`+0x020`, `Open`) delegates here via `[rax+0x08]` |
| 05 | `+0x028` | `OpenBulk(path, outPtr)` | `0x028C8220` | Slot 06 (`+0x030`, `OpenBulkDrm`) delegates here via `[rax+0x28]` |
| 07 | `+0x038` | `CreateBulk(path)` | `0x028C82E0` | Calls `CreateFileW` with `CREATE_ALWAYS` |
| 08 | `+0x040` | `CreateEx(path, share, flags)` | `0x01C09750` | Slot 09 (`+0x048`, `Create`) delegates here via `[rax+0x40]` |
| 23 | `+0x0B8` | `Delete(path)` | `0x028C8420` | |
| 24 | `+0x0C0` | `Rename(from, to)` | `0x028C8450` | Takes two path arguments |
| 26 | `+0x0D0` | `MakeDirectory(path)` | `0x05A17330` | |
| 27 | `+0x0D8` | `UnmakeDirectory(path)` | `0x028C84B0` | |
| 28 | `+0x0E0` | `GetDiskFreeSpace(path)` | `0x028C84E0` | |
| 31 | `+0x0F8` | `GetFileSize(path)` | `0x028C8530` | Called by `GetResourceInfo` (slot 53) |
| 33 | `+0x108` | `GetFileTime(path)` | `0x028C8580` | |
| 34 | `+0x110` | `SetFileTime(path, time)` | `0x05CD3C20` | |
| 35 | `+0x118` | `FindFileBeginEx(path, outData, filter)` | `0x028C85C0` | |
| 36 | `+0x120` | `FindFileBegin(path, outData)` | `0x05BB7530` | |
| 40 | `+0x140` | `FixRelativeName(dest, destSize, src)` | `0x00643BE0` | |
| 45 | `+0x168` | `GetAttributes(path)` | `0x0573D7F0` | Probed by `GetDeviceImpl` for existence checks |
| 46 | `+0x170` | `SetAttributes(path, attrs)` | `0x028C86B0` | |
| 62 | `+0x1F0` | `GetDebugName()` | `0x028C86F0` | Overridden to `"ViseVfs"` |

All remaining 63 slots (including `Read`, `ReadBulk`, `Write`, `Seek`, `Seek64`, `Close`, `CloseBulk`, `Size`, `Size64`, `FindFileNext`, `FindFileEnd`, `GetResourceInfo`, and DirectStorage/async helpers `66..80`) operate on file handles or delegate virtually through the overridden slots above.
