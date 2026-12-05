#!/usr/bin/env python3
"""Audit and sync VISE Luau LSP stubs and VS Code snippets against the C++ runtime.

Zero external dependencies (Python 3.11+ stdlib only).

Checks performed in `--check` mode:
  1. Extracts all `vise.*` functions, subtables, global functions (`WAIT`),
     `vise.version()` / `vise.stats()` return fields, `vise.ui.window` options,
     and `vise.ui.push_color` target names from `plugins/luau/src/plugin.cpp`.
  2. Extracts friendly key names from `plugins/luau/src/input_keys.cpp` (when present)
     and verifies `ViseKeyCode` covers them.
  3. Verifies `sdk/luau/vise.d.luau` declares every runtime export with zero missing
     or stale/extra entries.
  4. Verifies every `"NAMESPACE::NAME"` in `sdk/luau/vise.d.luau` exists in
     `profiles/natives.1.0.2.1.json`, has no duplicates, and every `ViseNative_<NS>`
     type is wired into `ViseKnownNativeName`.
  5. Verifies `sdk/vscode/vise-luau.code-snippets` is valid JSON and all referenced
     `vise.*` runtime calls and `"NAMESPACE::NAME"` natives are valid.

Optional generator:
  `--write-namespace-ref <path>` emits a compact Luau namespace reference stub
  listing all verified namespaces and counts from `profiles/natives.1.0.2.1.json`
  without bloating `sdk/luau/vise.d.luau`.

Usage:
  python3 scripts/sync-luau-stubs.py --check
  python3 scripts/sync-luau-stubs.py --check --json
  python3 scripts/sync-luau-stubs.py --write-namespace-ref sdk/luau/vise_namespaces.d.luau
"""

from __future__ import annotations

import argparse
import collections
import dataclasses
import json
import pathlib
import re
import sys
from typing import Any


REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_PLUGIN_CPP = REPO_ROOT / "plugins" / "luau" / "src" / "plugin.cpp"
DEFAULT_INPUT_KEYS_CPP = REPO_ROOT / "plugins" / "luau" / "src" / "input_keys.cpp"
DEFAULT_NATIVES_JSON = REPO_ROOT / "profiles" / "natives.1.0.2.1.json"
DEFAULT_VISE_D_LUAU = REPO_ROOT / "sdk" / "luau" / "vise.d.luau"
DEFAULT_SNIPPETS_JSON = REPO_ROOT / "sdk" / "vscode" / "vise-luau.code-snippets"

NATIVE_NAME_RE = re.compile(r'"([A-Z][A-Z0-9_]*::[A-Z0-9_]+)"')
VISE_CALL_RE = re.compile(r"\bvise\.([a-z_][a-z0-9_]*)(?:\.([a-z_][a-z0-9_]*))?")


@dataclasses.dataclass
class PluginExports:
    globals_funcs: set[str] = dataclasses.field(default_factory=set)
    top_level_funcs: set[str] = dataclasses.field(default_factory=set)
    namespaces: dict[str, set[str]] = dataclasses.field(default_factory=dict)
    version_fields: set[str] = dataclasses.field(default_factory=set)
    stats_fields: set[str] = dataclasses.field(default_factory=set)
    ui_color_targets: set[str] = dataclasses.field(default_factory=set)
    ui_window_options: set[str] = dataclasses.field(default_factory=set)

    def all_vise_paths(self) -> set[str]:
        paths = {f"vise.{fn}" for fn in self.top_level_funcs}
        for ns, funcs in self.namespaces.items():
            for fn in funcs:
                paths.add(f"vise.{ns}.{fn}")
        return paths


@dataclasses.dataclass
class LuauStubInfo:
    declared_globals: set[str] = dataclasses.field(default_factory=set)
    has_declare_vise: bool = False
    top_level_funcs: set[str] = dataclasses.field(default_factory=set)
    namespaces: dict[str, set[str]] = dataclasses.field(default_factory=dict)
    version_fields: set[str] = dataclasses.field(default_factory=set)
    stats_fields: set[str] = dataclasses.field(default_factory=set)
    ui_color_targets: set[str] = dataclasses.field(default_factory=set)
    ui_window_options: set[str] = dataclasses.field(default_factory=set)
    key_codes: set[str] = dataclasses.field(default_factory=set)
    native_blocks: dict[str, list[str]] = dataclasses.field(default_factory=dict)
    known_native_union: set[str] = dataclasses.field(default_factory=set)

    def all_vise_paths(self) -> set[str]:
        paths = {f"vise.{fn}" for fn in self.top_level_funcs}
        for ns, funcs in self.namespaces.items():
            for fn in funcs:
                paths.add(f"vise.{ns}.{fn}")
        return paths


@dataclasses.dataclass
class AuditIssue:
    severity: str  # "error" | "warning"
    category: str
    message: str


@dataclasses.dataclass
class AuditReport:
    issues: list[AuditIssue] = dataclasses.field(default_factory=list)
    runtime_vise_count: int = 0
    stub_vise_count: int = 0
    stub_native_count: int = 0
    catalog_native_count: int = 0
    snippets_checked: int = 0

    @property
    def errors(self) -> list[AuditIssue]:
        return [i for i in self.issues if i.severity == "error"]

    @property
    def warnings(self) -> list[AuditIssue]:
        return [i for i in self.issues if i.severity == "warning"]

    def to_dict(self) -> dict[str, Any]:
        return {
            "ok": len(self.errors) == 0,
            "runtime_vise_count": self.runtime_vise_count,
            "stub_vise_count": self.stub_vise_count,
            "stub_native_count": self.stub_native_count,
            "catalog_native_count": self.catalog_native_count,
            "snippets_checked": self.snippets_checked,
            "error_count": len(self.errors),
            "warning_count": len(self.warnings),
            "issues": [dataclasses.asdict(i) for i in self.issues],
        }


def _extract_cpp_function_body(cpp_text: str, signature_pattern: str) -> str:
    """Extract the brace-balanced body of a C++ function matching signature_pattern."""
    m = re.search(signature_pattern, cpp_text)
    if not m:
        raise ValueError(f"Could not locate C++ function matching: {signature_pattern}")
    brace_start = cpp_text.find("{", m.end() - 1)
    if brace_start < 0:
        raise ValueError(f"Could not locate opening brace for: {signature_pattern}")
    depth = 0
    i = brace_start
    n = len(cpp_text)
    in_string = False
    in_char = False
    in_line_comment = False
    in_block_comment = False
    while i < n:
        ch = cpp_text[i]
        nxt = cpp_text[i + 1] if i + 1 < n else ""
        if in_line_comment:
            if ch == "\n":
                in_line_comment = False
        elif in_block_comment:
            if ch == "*" and nxt == "/":
                in_block_comment = False
                i += 1
        elif in_string:
            if ch == "\\":
                i += 1
            elif ch == '"':
                in_string = False
        elif in_char:
            if ch == "\\":
                i += 1
            elif ch == "'":
                in_char = False
        else:
            if ch == "/" and nxt == "/":
                in_line_comment = True
                i += 1
            elif ch == "/" and nxt == "*":
                in_block_comment = True
                i += 1
            elif ch == '"':
                in_string = True
            elif ch == "'":
                in_char = True
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return cpp_text[brace_start + 1 : i]
        i += 1
    raise ValueError(f"Unbalanced braces in C++ function matching: {signature_pattern}")


def extract_plugin_exports(cpp_text: str) -> PluginExports:
    """Parse plugins/luau/src/plugin.cpp and extract all Luau runtime exports."""
    exports = PluginExports()

    install_body = _extract_cpp_function_body(cpp_text, r"int\s+Script::install_api\s*\(")

    # Track nested lua_createtable blocks.
    # Depth 0 = outside vise table; depth 1 = root `vise` table; depth 2 = subtable (e.g. `vise.ui`).
    table_depth = 0
    current_sub_funcs: set[str] = set()
    last_pushed_cfunc: str | None = None
    last_pushed_nil = False

    for raw_line in install_body.splitlines():
        line = raw_line.split("//", 1)[0].strip()
        if not line:
            continue

        if re.search(r"\blua_createtable\s*\(", line):
            table_depth += 1
            if table_depth == 2:
                current_sub_funcs = set()
            last_pushed_cfunc = None
            last_pushed_nil = False
            continue

        if re.search(r"\blua_pushnil\s*\(", line):
            last_pushed_nil = True
            last_pushed_cfunc = None
            continue

        m_cfunc = re.search(r'\blua_pushcfunction\s*\([^,]+,\s*[^,]+,\s*"([^"]+)"\s*\)', line)
        if m_cfunc:
            last_pushed_cfunc = m_cfunc.group(1)
            last_pushed_nil = False
            continue

        m_global = re.search(r'\blua_setglobal\s*\([^,]+,\s*"([^"]+)"\s*\)', line)
        if m_global:
            gname = m_global.group(1)
            if not last_pushed_nil and gname != "vise":
                exports.globals_funcs.add(gname)
            elif gname == "vise":
                table_depth = max(0, table_depth - 1)
            last_pushed_nil = False
            continue

        m_field = re.search(r'\blua_setfield\s*\([^,]+,\s*-2,\s*"([^"]+)"\s*\)', line)
        if m_field:
            fname = m_field.group(1)
            if table_depth == 1:
                exports.top_level_funcs.add(fname)
            elif table_depth == 2:
                if last_pushed_cfunc is not None:
                    current_sub_funcs.add(fname)
                else:
                    # Closing a subtable: lua_setreadonly(...) then lua_setfield(vm, -2, "<ns>")
                    exports.namespaces[fname] = set(current_sub_funcs)
                    current_sub_funcs = set()
                    table_depth = 1
            last_pushed_cfunc = None
            last_pushed_nil = False
            continue

        if re.search(r"\blua_setreadonly\s*\(", line):
            # Signals that the next lua_setfield closes the subtable (not a cfunc)
            last_pushed_cfunc = None
            continue

    # Extract vise.version() return table fields
    version_body = _extract_cpp_function_body(cpp_text, r"int\s+Script::version\s*\(")
    for m in re.finditer(r'\blua_setfield\s*\([^,]+,\s*-2,\s*"([^"]+)"\s*\)', version_body):
        exports.version_fields.add(m.group(1))

    # Extract vise.stats() return table fields
    stats_body = _extract_cpp_function_body(cpp_text, r"int\s+Script::stats\s*\(")
    for m in re.finditer(r'\blua_setfield\s*\([^,]+,\s*-2,\s*"([^"]+)"\s*\)', stats_body):
        exports.stats_fields.add(m.group(1))

    # Extract parse_ui_color_target string names
    color_body = _extract_cpp_function_body(cpp_text, r"uint32_t\s+parse_ui_color_target\s*\(")
    for m in re.finditer(r'key\s*==\s*"([^"]+)"', color_body):
        exports.ui_color_targets.add(m.group(1))

    # Extract Script::ui_window option keys
    win_body = _extract_cpp_function_body(cpp_text, r"int\s+Script::ui_window\s*\(")
    for m in re.finditer(r'read_opt_table_(?:float|bool)\s*\([^,]+,\s*\d+,\s*"([^"]+)"', win_body):
        exports.ui_window_options.add(m.group(1))
    if "read_opt_bg_color" in win_body:
        exports.ui_window_options.add("bg")

    return exports


def extract_input_key_names(cpp_text: str) -> set[str]:
    """Extract canonical named key strings from plugins/luau/src/input_keys.cpp."""
    keys: set[str] = set()
    for array_name in ("kNamedKeys", "kExtraPunctuation"):
        m = re.search(rf"{array_name}\s*\{{\{{(.*?)\}}\}};", cpp_text, re.DOTALL)
        if not m:
            continue
        for entry in re.finditer(r'\{\s*"([^"]+)"\s*,', m.group(1)):
            keys.add(entry.group(1))
    return keys


def _extract_luau_brace_type(stub_text: str, type_name: str) -> str | None:
    """Extract the `{ ... }` body of a Luau `type <type_name> = { ... }` declaration."""
    m = re.search(rf"\btype\s+{re.escape(type_name)}\s*=\s*\{{", stub_text)
    if not m:
        return None
    start = m.end() - 1
    depth = 0
    for i in range(start, len(stub_text)):
        ch = stub_text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return stub_text[start + 1 : i]
    return None


def _extract_luau_union_block(stub_text: str, type_name: str) -> str | None:
    """Extract lines of a Luau union `type <type_name> = ...` until the next blank line or type/declare."""
    m = re.search(rf"^type\s+{re.escape(type_name)}\s*=", stub_text, re.MULTILINE)
    if not m:
        return None
    rest = stub_text[m.end() :]
    lines: list[str] = []
    for line in rest.splitlines():
        stripped = line.strip()
        if not stripped and lines:
            break
        if stripped.startswith(("type ", "declare ")):
            break
        lines.append(line)
    return "\n".join(lines)


def _extract_table_fields(block: str) -> dict[str, str]:
    """Extract top-level `field_name: type_expr` entries from a Luau table type body."""
    fields: dict[str, str] = {}
    depth = 0
    for raw_line in block.splitlines():
        line = raw_line.split("--", 1)[0].strip()
        if not line:
            continue
        if depth == 0:
            m = re.match(r"^([A-Za-z_][A-Za-z0-9_]*)\s*:\s*(.+)$", line)
            if m:
                fields[m.group(1)] = m.group(2).rstrip(",").strip()
        depth += line.count("(") + line.count("{") - line.count(")") - line.count("}")
        if depth < 0:
            depth = 0
    return fields


def extract_luau_stub(stub_text: str) -> LuauStubInfo:
    """Parse sdk/luau/vise.d.luau and extract all declared APIs, structs, and natives."""
    info = LuauStubInfo()

    for m in re.finditer(r"^declare\s+function\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", stub_text, re.MULTILINE):
        info.declared_globals.add(m.group(1))
    info.has_declare_vise = bool(re.search(r"^declare\s+vise\s*:\s*ViseApi\b", stub_text, re.MULTILINE))

    vise_api_block = _extract_luau_brace_type(stub_text, "ViseApi")
    if vise_api_block is not None:
        fields = _extract_table_fields(vise_api_block)
        for name, rhs in fields.items():
            if rhs.startswith("("):
                info.top_level_funcs.add(name)
            elif re.match(r"^Vise[A-Za-z0-9_]+Api$", rhs):
                sub_block = _extract_luau_brace_type(stub_text, rhs)
                if sub_block is not None:
                    sub_fields = _extract_table_fields(sub_block)
                    info.namespaces[name] = set(sub_fields.keys())
                else:
                    info.namespaces[name] = set()

    ver_block = _extract_luau_brace_type(stub_text, "ViseVersionInfo")
    if ver_block is not None:
        info.version_fields = set(_extract_table_fields(ver_block).keys())

    stats_block = _extract_luau_brace_type(stub_text, "ViseRuntimeStats")
    if stats_block is not None:
        info.stats_fields = set(_extract_table_fields(stats_block).keys())

    win_block = _extract_luau_brace_type(stub_text, "ViseUiWindowOptions")
    if win_block is not None:
        info.ui_window_options = set(_extract_table_fields(win_block).keys())

    color_union = _extract_luau_union_block(stub_text, "ViseUiColorTarget")
    if color_union is not None:
        info.ui_color_targets = set(re.findall(r'"([^"]+)"', color_union))

    keycode_union = _extract_luau_union_block(stub_text, "ViseKeyCode")
    if keycode_union is not None:
        info.key_codes = set(re.findall(r'"((?:[^"\\]|\\.)*)"', keycode_union))

    for m in re.finditer(r"^type\s+ViseNative_([A-Z0-9_]+)\s*=", stub_text, re.MULTILINE):
        ns = m.group(1)
        block = _extract_luau_union_block(stub_text, f"ViseNative_{ns}")
        if block is not None:
            info.native_blocks[ns] = NATIVE_NAME_RE.findall(block)

    known_union = _extract_luau_union_block(stub_text, "ViseKnownNativeName")
    if known_union is not None:
        info.known_native_union = set(re.findall(r"\bViseNative_([A-Z0-9_]+)\b", known_union))

    return info


def load_native_catalog(natives_json_path: pathlib.Path) -> tuple[set[str], dict[str, list[str]]]:
    """Load canonical native names and namespace grouping from profiles/natives.*.json."""
    data = json.loads(natives_json_path.read_text(encoding="utf-8"))
    all_names: set[str] = set()
    by_ns: dict[str, list[str]] = collections.defaultdict(list)
    for entry in data.get("natives", []):
        name = entry.get("name", "")
        if "::" in name:
            all_names.add(name)
            ns = name.split("::", 1)[0]
            by_ns[ns].append(name)
    for ns in by_ns:
        by_ns[ns].sort()
    return all_names, dict(by_ns)


def audit_luau_stubs(
    *,
    plugin_cpp: pathlib.Path,
    vise_d_luau: pathlib.Path,
    natives_json: pathlib.Path,
    input_keys_cpp: pathlib.Path | None = None,
    snippets_json: pathlib.Path | None = None,
) -> AuditReport:
    """Run full cross-audit of C++ runtime exports, vise.d.luau, natives catalog, and snippets."""
    report = AuditReport()

    exports = extract_plugin_exports(plugin_cpp.read_text(encoding="utf-8"))
    stub = extract_luau_stub(vise_d_luau.read_text(encoding="utf-8"))
    catalog_names, _ = load_native_catalog(natives_json)

    runtime_paths = exports.all_vise_paths()
    stub_paths = stub.all_vise_paths()
    report.runtime_vise_count = len(runtime_paths)
    report.stub_vise_count = len(stub_paths)
    report.catalog_native_count = len(catalog_names)

    # 1. Global declarations
    if not stub.has_declare_vise:
        report.issues.append(
            AuditIssue("error", "global", "Missing `declare vise: ViseApi` in vise.d.luau")
        )
    for g in sorted(exports.globals_funcs - stub.declared_globals):
        report.issues.append(
            AuditIssue("error", "global", f"Global function `{g}` exported in plugin.cpp is missing from vise.d.luau")
        )
    for g in sorted(stub.declared_globals - exports.globals_funcs):
        report.issues.append(
            AuditIssue("error", "global", f"Global function `{g}` declared in vise.d.luau is not exported by plugin.cpp")
        )

    # 2. All vise.* API paths
    for path in sorted(runtime_paths - stub_paths):
        report.issues.append(
            AuditIssue("error", "api_missing", f"Runtime export `{path}` is missing from vise.d.luau")
        )
    for path in sorted(stub_paths - runtime_paths):
        report.issues.append(
            AuditIssue("error", "api_extra", f"Stub declaration `{path}` in vise.d.luau does not exist in plugin.cpp")
        )

    # 3. Structured return/option types
    def _check_field_set(label: str, runtime_set: set[str], stub_set: set[str]) -> None:
        for f in sorted(runtime_set - stub_set):
            report.issues.append(
                AuditIssue("error", "type_drift", f"{label}: runtime field `{f}` is missing from vise.d.luau")
            )
        for f in sorted(stub_set - runtime_set):
            report.issues.append(
                AuditIssue("error", "type_drift", f"{label}: stub field `{f}` does not exist in plugin.cpp")
            )

    _check_field_set("ViseVersionInfo", exports.version_fields, stub.version_fields)
    _check_field_set("ViseRuntimeStats", exports.stats_fields, stub.stats_fields)
    _check_field_set("ViseUiColorTarget", exports.ui_color_targets, stub.ui_color_targets)
    _check_field_set("ViseUiWindowOptions", exports.ui_window_options, stub.ui_window_options)

    # 4. Input key names (optional when input_keys.cpp is supplied and exists)
    if input_keys_cpp is not None and input_keys_cpp.is_file():
        runtime_keys = extract_input_key_names(input_keys_cpp.read_text(encoding="utf-8"))
        missing_keys = sorted(runtime_keys - stub.key_codes)
        if missing_keys:
            report.issues.append(
                AuditIssue(
                    "error",
                    "key_codes",
                    f"ViseKeyCode is missing {len(missing_keys)} named key(s) from input_keys.cpp: "
                    + ", ".join(missing_keys[:8])
                    + (" ..." if len(missing_keys) > 8 else ""),
                )
            )

    # 5. Native autocomplete blocks vs profiles/natives.1.0.2.1.json
    total_stub_natives = 0
    for ns, names in sorted(stub.native_blocks.items()):
        total_stub_natives += len(names)
        if ns not in stub.known_native_union:
            report.issues.append(
                AuditIssue(
                    "error",
                    "native_union",
                    f"`ViseNative_{ns}` is defined in vise.d.luau but not included in `ViseKnownNativeName`",
                )
            )
        counts = collections.Counter(names)
        for dup, cnt in sorted(counts.items()):
            if cnt > 1:
                report.issues.append(
                    AuditIssue("error", "native_duplicate", f"Duplicate native `{dup}` ({cnt}x) in `ViseNative_{ns}`")
                )
        for name in names:
            if not name.startswith(f"{ns}::"):
                report.issues.append(
                    AuditIssue("error", "native_namespace", f"Native `{name}` placed in wrong block `ViseNative_{ns}`")
                )
            if name not in catalog_names:
                report.issues.append(
                    AuditIssue("error", "native_unknown", f"Native `{name}` in vise.d.luau is absent from {natives_json.name}")
                )

    for ns in sorted(stub.known_native_union - set(stub.native_blocks.keys())):
        report.issues.append(
            AuditIssue(
                "error",
                "native_union",
                f"`ViseKnownNativeName` references undefined type `ViseNative_{ns}`",
            )
        )

    report.stub_native_count = total_stub_natives

    # 6. VS Code snippets audit (optional when snippets_json is supplied and exists)
    if snippets_json is not None and snippets_json.is_file():
        try:
            snippets_data = json.loads(snippets_json.read_text(encoding="utf-8"))
        except json.JSONDecodeError as exc:
            report.issues.append(
                AuditIssue("error", "snippets_json", f"Invalid JSON in {snippets_json.name}: {exc}")
            )
            snippets_data = {}

        if isinstance(snippets_data, dict):
            valid_ns = set(exports.namespaces.keys())
            valid_top = set(exports.top_level_funcs)
            for title, entry in snippets_data.items():
                report.snippets_checked += 1
                body_lines = entry.get("body", []) if isinstance(entry, dict) else []
                body = "\n".join(str(line) for line in body_lines)

                for nat in NATIVE_NAME_RE.findall(body):
                    if nat not in catalog_names:
                        report.issues.append(
                            AuditIssue(
                                "error",
                                "snippet_native",
                                f"Snippet `{title}` references unknown native `{nat}`",
                            )
                        )

                for m in VISE_CALL_RE.finditer(body):
                    first, second = m.group(1), m.group(2)
                    if second is not None:
                        if first not in valid_ns:
                            report.issues.append(
                                AuditIssue(
                                    "error",
                                    "snippet_api",
                                    f"Snippet `{title}` references unknown namespace `vise.{first}.{second}`",
                                )
                            )
                        elif second not in exports.namespaces[first]:
                            report.issues.append(
                                AuditIssue(
                                    "error",
                                    "snippet_api",
                                    f"Snippet `{title}` references unknown API `vise.{first}.{second}`",
                                )
                            )
                    else:
                        if first not in valid_top and first not in valid_ns:
                            report.issues.append(
                                AuditIssue(
                                    "error",
                                    "snippet_api",
                                    f"Snippet `{title}` references unknown API `vise.{first}`",
                                )
                            )

    return report


def generate_namespace_reference(natives_json_path: pathlib.Path) -> str:
    """Generate a compact Luau namespace reference stub from profiles/natives.*.json."""
    data = json.loads(natives_json_path.read_text(encoding="utf-8"))
    build = data.get("build", "unknown")
    all_names, by_ns = load_native_catalog(natives_json_path)

    lines = [
        "-- Auto-generated by scripts/sync-luau-stubs.py — do not edit manually.",
        f"-- Compact GTA VI {build} native namespace reference ({len(all_names)} natives across {len(by_ns)} namespaces).",
        "-- Use alongside sdk/luau/vise.d.luau when inspecting available native namespaces.",
        "",
        "export type ViseNativeNamespace =",
    ]
    for ns in sorted(by_ns.keys()):
        lines.append(f'    | "{ns}" -- {len(by_ns[ns])} natives')
    lines.append("")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Audit sdk/luau/vise.d.luau and VS Code snippets against plugin.cpp and natives JSON."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Audit vise.d.luau and snippets; exit non-zero on any drift.",
    )
    parser.add_argument(
        "--json",
        action="store_true",
        help="Emit machine-readable JSON audit report.",
    )
    parser.add_argument(
        "--write-namespace-ref",
        type=pathlib.Path,
        default=None,
        help="Write a compact Luau namespace reference stub to the given path.",
    )
    parser.add_argument("--plugin-cpp", type=pathlib.Path, default=DEFAULT_PLUGIN_CPP)
    parser.add_argument("--input-keys-cpp", type=pathlib.Path, default=DEFAULT_INPUT_KEYS_CPP)
    parser.add_argument("--natives-json", type=pathlib.Path, default=DEFAULT_NATIVES_JSON)
    parser.add_argument("--vise-d-luau", type=pathlib.Path, default=DEFAULT_VISE_D_LUAU)
    parser.add_argument("--snippets-json", type=pathlib.Path, default=DEFAULT_SNIPPETS_JSON)
    args = parser.parse_args(argv)

    if args.write_namespace_ref is not None:
        content = generate_namespace_reference(args.natives_json)
        args.write_namespace_ref.parent.mkdir(parents=True, exist_ok=True)
        args.write_namespace_ref.write_text(content, encoding="utf-8")
        if not args.check:
            print(f"Wrote namespace reference stub to {args.write_namespace_ref}")
            return 0

    report = audit_luau_stubs(
        plugin_cpp=args.plugin_cpp,
        vise_d_luau=args.vise_d_luau,
        natives_json=args.natives_json,
        input_keys_cpp=args.input_keys_cpp,
        snippets_json=args.snippets_json,
    )

    if args.json:
        print(json.dumps(report.to_dict(), indent=2))
    else:
        if report.errors:
            for issue in report.issues:
                print(f"[{issue.severity.upper()}] ({issue.category}) {issue.message}", file=sys.stderr)
            print(
                f"FAIL: {len(report.errors)} error(s), {len(report.warnings)} warning(s) "
                f"(runtime={report.runtime_vise_count}, stub={report.stub_vise_count}, "
                f"natives={report.stub_native_count}/{report.catalog_native_count})",
                file=sys.stderr,
            )
        else:
            print(
                f"OK: vise.d.luau & snippets verified "
                f"({report.runtime_vise_count} vise.* exports, "
                f"{report.stub_native_count}/{report.catalog_native_count} natives, "
                f"{report.snippets_checked} snippets) - 0 error(s), {len(report.warnings)} warning(s)"
            )

    return 1 if report.errors else 0


if __name__ == "__main__":
    raise SystemExit(main())
