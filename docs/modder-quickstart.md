# VISE 5-Minute Modder Quickstart

Go from zero to a validated, IDE-assisted GTA VI (`1.0.2.1`) mod mounted inside `vise-menu` in five minutes.

For the full C++20 / C11 / Luau API reference and `1.0.2.1` ABI gotchas, see [docs/modding-guide.md](modding-guide.md).

---

## 1. Scaffold a Mod with the VS Code Modder Kit

Use `vise-manage.py new-mod` with `--with-vscode` to generate a ready-to-run mod project and drop the VISE VS Code Modder Kit (`tasks.json`, `vise.ini.schema.json`, `settings.json`, and Luau/C++ snippets) into `.vscode/`:

```bash
# Luau script mod
python scripts/vise-manage.py new-mod MyFirstMod --template luau --out ./my-first-mod --with-vscode

# Native C++20 (.asi / .so) mod
python scripts/vise-manage.py new-mod MyNativeMod --template cpp --out ./my-native-mod --with-vscode
```

What `--with-vscode` sets up automatically in `.vscode/`:
- `settings.json` — wires `luau-lsp` to `sdk/luau/vise.d.luau` (all **6,829** `1.0.2.1` natives across 58 namespaces).
- `tasks.json` — adds **VISE: Validate Luau Scripts** (default test task), **VISE: Run Offline Luau Demo**, and **VISE: Doctor Check**.
- `vise.ini.schema.json` — JSON Schema for `vise.ini` keys and bounds.
- `vise-luau.code-snippets` & `vise-cpp.code-snippets` — one-keystroke boilerplates.

---

## 2. Reuse Shared Modules via `require("math_helpers")`

VISE's Luau runtime includes a sandboxed `require()` loader that resolves modules strictly inside `<scripts_dir>/lib/<module>.luau` (blocking `..`, absolute paths, reserved device names, and symlinks; max module nesting depth 4, max require depth 16).

Two shared modules ship under `scripts/lib/`:
- `scripts/lib/math_helpers.luau` — pure-Luau math and 3D vector helpers (`clamp`, `lerp`, `inv_lerp`, `remap`, `smoothstep`, `deg_to_rad`, `rad_to_deg`, `round`, `vec3_dist`, `vec3_dist_sq`, `vec3_lerp`, `vec3_dot`, `vec3_len`, `vec3_normalize`), safe in init, tick, and UI callbacks.
- `scripts/lib/vise_helpers.luau` — shared GTA VI `1.0.2.1` gameplay helpers.

```luau
-- scripts/my_speed_check.luau
local Math = require("math_helpers")

local anchor_x, anchor_y, anchor_z = 0.0, 0.0, 10.0

function on_tick()
    local dist = Math.vec3_dist(anchor_x, anchor_y, anchor_z, 12.5, -4.0, 10.0)
    local pct  = Math.clamp(Math.inv_lerp(0.0, 100.0, dist), 0.0, 1.0)
    local deg  = Math.round(Math.rad_to_deg(1.5707963))
    -- Use pct / deg in your HUD or logic
    WAIT(250)
end
```

See [`scripts/examples/speed_trap.luau`](../scripts/examples/speed_trap.luau) and [`scripts/examples/quick_bookmarks.luau`](../scripts/examples/quick_bookmarks.luau) for full showcase scripts using `require("math_helpers")`.

---

## 3. Configure `vise.ini` Luau Limits

By default, `vise-luau` caps watched scripts to keep memory bounded. You can raise or tighten these limits in `vise.ini` (under `[vise]` or `[luau]`, located at `<scripts_dir>/../vise.ini` or `<scripts_dir>/vise.ini`):

```ini
[vise]
tick_hz = 60
log_level = info
enable_luau_watch = true

# Configurable Luau runtime limits (clamped safely on load)
max_scripts = 16
max_source_bytes = 131072
max_storage_bytes = 131072
```

| Key | Default | Allowed Range (Clamped) | Purpose |
| :--- | :--- | :--- | :--- |
| `max_scripts` | `8` | `1 .. 64` | Maximum watched `.luau` scripts loaded concurrently |
| `max_source_bytes` | `65536` (64 KiB) | `4096 .. 1048576` (4 KiB .. 1 MiB) | Max UTF-8 source size per `.luau` script or `require()` module |
| `max_storage_bytes` | `65536` (64 KiB) | `4096 .. 1048576` (4 KiB .. 1 MiB) | Max JSON size per script's `vise.storage` KV store |

Out-of-range values are automatically clamped into their safe bounds, and `vise-manage.py doctor --target <dir>` validates your `vise.ini` against the same rules.

---

## 4. Mount Custom Controls in `vise-menu` ("Extensions & Custom Menus")

You can add your own submenus, buttons, and toggles directly inside `vise-menu`'s **Extensions & Custom Menus** page without building a custom D3D11 overlay.

### Option A: Native C++ / C11 Plugins (`vise_menu_ext_v1`)

`vise-menu.asi` exports an append-only C11 vtable via `vise_menu_get_ext_v1()` (defined in `plugins/vise-menu/src/plugin_menu_registry.hpp`). Resolve it at runtime and check `vise_menu_ext_compatible(ext)`:

```cpp
#include <windows.h>
#include "plugin_menu_registry.hpp" // or copy the C11 vise_menu_ext_v1 struct

using get_ext_v1_fn = const vise_menu_ext_v1* (VISE_CALL*)(void);

static vise_menu_ext_handle_t g_submenu = 0;
static vise_menu_ext_handle_t g_toggle  = 0;
static vise_menu_ext_handle_t g_action  = 0;

static void VISE_CALL on_turbo_toggle(void* /*user*/, int32_t enabled) {
    // React to toggle ON/OFF on the menu action callback
    (void)enabled;
}

static void VISE_CALL on_reset_action(void* /*user*/) {
    // Trigger one-shot action
}

void register_my_menu() {
    HMODULE menu_mod = GetModuleHandleW(L"vise-menu.asi");
    if (!menu_mod) return;

    auto get_ext = reinterpret_cast<get_ext_v1_fn>(
        GetProcAddress(menu_mod, "vise_menu_get_ext_v1"));
    const vise_menu_ext_v1* ext = get_ext ? get_ext() : nullptr;
    if (!vise_menu_ext_compatible(ext)) return;

    ext->register_submenu("my_mod", "My Mod", "Custom controls for My Mod", &g_submenu);
    ext->register_toggle("my_mod", "Turbo Boost", "Enable turbo boost", 0,
                         on_turbo_toggle, nullptr, &g_toggle);
    ext->register_action("my_mod", "Reset State", "Restore defaults",
                         on_reset_action, nullptr, &g_action);
}
```

Clean up in `vise_plugin_shutdown()` with `ext->unregister_item(...)` and `ext->unregister_submenu(g_submenu)`. Up to **64** extension submenus and **512** items are supported.

### Option B: Luau Scripts (`%LOCALAPPDATA%\VISE\custom_menu.json`)

Write a UTF-8 JSON file (up to 256 KiB) at `%LOCALAPPDATA%\VISE\custom_menu.json`:

```json
{
  "menus": [
    {
      "id": "speed_tools",
      "title": "Speed Tools",
      "description": "Custom Luau controls",
      "items": [
        {
          "id": "radar_enabled",
          "label": "Speed Trap Radar",
          "description": "Toggle live speed trap HUD",
          "type": "toggle",
          "value": false
        },
        {
          "id": "clear_records",
          "label": "Clear Top Speeds",
          "description": "Reset saved speed trap records",
          "type": "action"
        }
      ]
    }
  ]
}
```

Open **VISE Menu -> Extensions & Custom Menus** (or select **Refresh Script Menus (`custom_menu.json`)**). Whenever a user activates an item, `vise-menu` atomically writes `%LOCALAPPDATA%\VISE\custom_menu_cmd.json`:

```json
{
  "seq": 1,
  "menu_id": "speed_tools",
  "item_id": "radar_enabled",
  "type": "toggle",
  "value": true
}
```

Watch `seq` in your script/tool to dispatch actions or toggle states cleanly without duplicating commands.

---

## 5. Validate Scripts Before Launching

Run the strict static validator to catch bad 64-bit native hashes, ABI crash hazards, radian-vs-degree traps, UI-thread native calls, invalid key names, and scripts exceeding the 64 KiB default source cap:

```bash
python scripts/validate-luau-scripts.py scripts/ --strict --check
```

You can also invoke it through `vise-manage` or VS Code's default test task (`Ctrl+Shift+B` / `Terminal -> Run Test Task -> VISE: Validate Luau Scripts`):

```bash
python scripts/vise-manage.py validate scripts/ --strict
```

---

## 6. Diff Future Game Builds with `profile-diff.py`

When a new GTA VI build drops, compare your existing `1.0.2.1` profile or native map against the new build to spot RVA shifts, rehashed/renamed natives, and breaking ABI changes before updating your mods:

```bash
# Diff two native maps (vise.native_map.v1)
python scripts/profile-diff.py \
    profiles/natives.1.0.2.1.json \
    profiles/natives.1.0.3.0.json \
    --markdown-out build-diff.md \
    --json-out build-diff.json

# Diff two build profiles (vise.profile.v1) and fail CI on breaking ABI/signature changes
python scripts/profile-diff.py \
    profiles/1.0.2.1.json \
    profiles/1.0.3.0.json \
    --fail-on-breaking
```

`profile-diff.py` reports:
- Added, removed, renamed, rehashed, and RVA-shifted natives grouped by namespace.
- RVA delta statistics (`min`, `max`, `median`, `common_deltas`) to accelerate pattern/offset migration.
- Added, removed, RVA-shifted, and prologue-changed hooks/patterns.
- Breaking warnings (`RETURN_TYPE_CHANGED`, `SIGNATURE_CHANGED`, `PARAMS_ABI_CHANGED`, `CELL_COUNT_CHANGED`, etc.) with a non-zero exit code when `--fail-on-breaking` is set.
