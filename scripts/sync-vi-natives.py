#!/usr/bin/env python3
"""Sync VISE's GTA VI 1.0.2.1 native catalog with ragetools/vi-natives.

Cross-references every entry in ragetools/vi-natives (vi-natives.json) against
verified 1.0.2.1 handler RVAs (handlers.tsv) and generates:
  - profiles/natives.1.0.2.1.json  (vise.native_map.v1 runtime catalog)
  - sdk/include/vise_natives.hpp   (header-only C++20 namespace constants)
  - sdk/luau/vise.d.luau           (Luau LSP type definitions & autocomplete)
"""

from __future__ import annotations

import argparse
import collections
import csv
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

BUILD_ID = "1.0.2.1"
SCHEMA_ID = "vise.native_map.v1"
MAX_NATIVE_MAP_JSON_BYTES = 16 * 1024 * 1024

# Existing VISE canonical names preserved in profiles/natives.1.0.2.1.json for
# backward compatibility with CTest suites and existing Luau scripts.
# sdk/include/vise_natives.hpp exposes BOTH the upstream ragetools name and the
# compatibility alias for every entry in this table.
COMPAT_JSON_NAME_OVERRIDES: dict[int, tuple[str, str]] = {
    0x3C0878C4D64CF2F8: ("MAP", "_GET_WAYPOINT_COORDS"),
    0xB97496400434A90C: ("WEAPON", "_SET_PED_INFINITE_AMMO_ALL"),
    0x494358BE0455E1F9: ("WEAPON", "_SET_PED_INFINITE_AMMO_CLIP"),
    0x88C97E5E37D82C5F: ("PLAYER", "SET_PLAYER_WANTED_LEVEL"),
}

# Names checked by hosts/test-host/native_registry_tests.cpp.
REQUIRED_CTEST_NAMES: tuple[str, ...] = (
    "PLAYER::PLAYER_PED_ID",
    "ENTITY::GET_ENTITY_COORDS",
    "CLOCK::GET_CLOCK_HOURS",
    "WEAPON::_SET_PED_INFINITE_AMMO_ALL",
    "MAP::_GET_WAYPOINT_COORDS",
    "VEHICLE::SET_VEHICLE_FORWARD_SPEED",
    "MISC::SET_TIME_SCALE",
)

# Primary gameplay/scripting namespaces included in Luau LSP string-literal
# autocomplete unions so VS Code / luau-lsp stays fast while covering key APIs.
LUAU_AUTOCOMPLETE_NAMESPACES: tuple[str, ...] = (
    "PLAYER",
    "ENTITY",
    "PED",
    "VEHICLE",
    "WEAPON",
    "CLOCK",
    "CAMERA",
    "MAP",
    "MISC",
    "STREAMING",
    "TASK",
    "HUD",
    "GRAPHICS",
    "AUDIO",
    "FIRE",
    "LAW",
    "OBJECT",
    "PAD",
)

# Confidence tags considered high-confidence for Luau LSP autocomplete unions.
HIGH_CONFIDENCE_EXACT: frozenset[str] = frozenset(
    {
        "corroborated",
        "verified-high",
        "verified-medium",
        "verified-descriptive",
        "inferred-high",
        "rage.tools hash-proven",
        "rage.tools hash-rdr3-community",
        "rage.tools exe-ghidra-consensus-3",
        "rage.tools exe-ghidra-consensus",
        "rage.tools exe-ghidra-adjudicated",
        "rage.tools exe-ghidra-official",
        "rage.tools exe-ghidra-medium-official",
        "rage.tools exe-ghidra",
        "rage.tools exe-behaviour",
        "rage.tools exe-behaviour+list",
        "rage.tools model-verified",
        "rage.tools context+layout",
        "rage.tools context+layout+scripthook-vi",
        "rage.tools context+layout+model",
        "rage.tools layout",
        "rage.tools layout+scripthook-vi",
        "rage.tools iter1-high",
        "rage.tools iter1-official",
        "rage.tools iter2-high",
        "rage.tools iter2-official",
        "rage.tools r1-high",
        "rage.tools r1-official",
        "rage.tools r2-official",
    }
)

# C++20 keywords and alternative tokens.
CPP_KEYWORDS: frozenset[str] = frozenset(
    {
        "alignas", "alignof", "and", "and_eq", "asm", "atomic_cancel",
        "atomic_commit", "atomic_noexcept", "auto", "bitand", "bitor", "bool",
        "break", "case", "catch", "char", "char8_t", "char16_t", "char32_t",
        "class", "compl", "concept", "const", "consteval", "constexpr",
        "constinit", "const_cast", "continue", "co_await", "co_return",
        "co_yield", "decltype", "default", "delete", "do", "double",
        "dynamic_cast", "else", "enum", "explicit", "export", "extern",
        "false", "float", "for", "friend", "goto", "if", "inline", "int",
        "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
        "nullptr", "operator", "or", "or_eq", "private", "protected", "public",
        "reflexpr", "register", "reinterpret_cast", "requires", "return",
        "short", "signed", "sizeof", "static", "static_assert", "static_cast",
        "struct", "switch", "synchronized", "template", "this", "thread_local",
        "throw", "true", "try", "typedef", "typeid", "typename", "union",
        "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while",
        "xor", "xor_eq",
    }
)

# Well-known Win32 <Windows.h> preprocessor macros that must never be used raw
# as unqualified C++ identifiers in a public header.
WIN32_MACROS: frozenset[str] = frozenset(
    {
        "ABSOLUTE", "CALLBACK", "CDECL", "CONST", "CREATE_EVENT", "DELETE",
        "DIFFERENCE", "DOMAIN", "ERROR", "FALSE", "FAR", "FASTCALL", "IGNORE",
        "IN", "INFINITE", "INTERFACE", "MAX", "MEMORY", "MIN", "NEAR",
        "NO_ERROR", "NULL", "OPAQUE", "OPTIONAL", "OUT", "OVERFLOW", "PASCAL",
        "RELATIVE", "RGB", "SMALL", "STRICT", "TEXT", "TRANSPARENT", "TRUE",
        "UNDERFLOW", "VOID", "WAIT", "WINAPI",
        "CreateDialog", "CreateEvent", "CreateFile", "CreateFont", "CreateMutex",
        "CreateProcess", "CreateSemaphore", "CreateThread", "CreateWindow",
        "DeleteFile", "DrawText", "FindResource", "FormatMessage", "GetClassName",
        "GetCurrentTime", "GetMessage", "GetObject", "GetProp", "GetUserName",
        "LoadImage", "MessageBox", "PlaySound", "PostMessage", "SendMessage",
        "SetEvent", "SetPort", "SetProp", "Yield", "max", "min",
    }
)

IDENT_INVALID_RE = re.compile(r"[^A-Za-z0-9_]")


@dataclass(frozen=True)
class SyncedNative:
    hash_val: int
    rva_val: int
    upstream_ns: str
    upstream_name: str
    json_ns: str
    json_name: str
    confidence: str

    @property
    def hash_hex(self) -> str:
        return f"0x{self.hash_val:016X}"

    @property
    def rva_hex(self) -> str:
        return f"0x{self.rva_val:08X}"

    @property
    def json_full_name(self) -> str:
        return f"{self.json_ns}::{self.json_name}"

    @property
    def upstream_full_name(self) -> str:
        return f"{self.upstream_ns}::{self.upstream_name}"


def parse_hex_int(raw: str, bits: int, label: str) -> int:
    text = raw.strip()
    if not text.startswith(("0x", "0X")):
        raise ValueError(f"Expected 0x hex string for {label}, got {raw!r}")
    val = int(text, 16)
    if val <= 0 or val >= (1 << bits):
        raise ValueError(f"Out-of-range {bits}-bit value for {label}: {raw!r}")
    return val


def sanitize_cpp_identifier(name: str) -> str:
    cleaned = IDENT_INVALID_RE.sub("_", name)
    if not cleaned:
        cleaned = "_UNNAMED"
    if cleaned[0].isdigit():
        cleaned = f"_{cleaned}"
    if cleaned in CPP_KEYWORDS or cleaned.lower() in CPP_KEYWORDS or cleaned in WIN32_MACROS:
        cleaned = f"{cleaned}_"
    return cleaned


def load_handlers_tsv(path: Path) -> dict[int, int]:
    handlers: dict[int, int] = {}
    with path.open("r", encoding="utf-8", newline="") as handle:
        reader = csv.DictReader(handle, delimiter="\t")
        if not reader.fieldnames or "hash" not in reader.fieldnames or "rva" not in reader.fieldnames:
            raise ValueError(f"{path} is missing required 'hash'/'rva' columns")
        for row in reader:
            h = parse_hex_int(row["hash"], 64, "handlers.tsv hash")
            rva = parse_hex_int(row["rva"], 32, "handlers.tsv rva")
            if h in handlers and handlers[h] != rva:
                raise ValueError(f"Conflicting RVA in handlers.tsv for 0x{h:016X}")
            handlers[h] = rva
    return handlers


def load_and_crossref(
    vi_natives_path: Path, handlers: dict[int, int]
) -> tuple[list[SyncedNative], dict[str, int]]:
    with vi_natives_path.open("r", encoding="utf-8") as handle:
        raw = json.load(handle)

    if not isinstance(raw, dict):
        raise ValueError("vi-natives.json root must be a namespace-keyed object")

    stats = {
        "upstream_namespaces": len(raw),
        "upstream_total": 0,
        "skipped_not_in_handlers": 0,
        "rva_mismatches": 0,
        "disambiguated_names": 0,
        "compat_overrides": 0,
    }

    # First pass: collect every entry that exists in handlers.tsv.
    candidates: list[tuple[int, int, str, str, str]] = []
    seen_hashes: set[int] = set()
    for ns, entries in sorted(raw.items()):
        if not isinstance(entries, dict):
            raise ValueError(f"Namespace {ns!r} must map hash -> object")
        for hash_str, info in sorted(entries.items()):
            stats["upstream_total"] += 1
            h = parse_hex_int(hash_str, 64, f"{ns} hash")
            if h in seen_hashes:
                raise ValueError(f"Duplicate hash 0x{h:016X} in vi-natives.json")
            seen_hashes.add(h)

            if h not in handlers:
                stats["skipped_not_in_handlers"] += 1
                continue

            rva = handlers[h]
            research = info.get("research") or {}
            if isinstance(research, dict) and research.get("rva"):
                research_rva = parse_hex_int(str(research["rva"]), 32, f"{ns} research.rva")
                if research_rva != rva:
                    stats["rva_mismatches"] += 1

            raw_name = str(info.get("name", "")).strip()
            if not raw_name:
                raw_name = f"_0x{h:016X}"
            confidence = str(info.get("confidence", "")).strip()
            candidates.append((h, rva, ns, raw_name, confidence))

    # Disambiguate any duplicate upstream NS::NAME deterministically.
    upstream_counts = collections.Counter((ns, name) for _, _, ns, name, _ in candidates)
    used_upstream_names: set[tuple[str, str]] = set()
    used_json_names: set[tuple[str, str]] = set()

    synced: list[SyncedNative] = []
    for h, rva, ns, raw_name, confidence in candidates:
        up_name = raw_name
        if upstream_counts[(ns, raw_name)] > 1 or (ns, up_name) in used_upstream_names:
            suffix = f"_{h & 0xFFFF:04X}"
            up_name = f"{raw_name}{suffix}"
            if (ns, up_name) in used_upstream_names:
                up_name = f"{raw_name}_{h & 0xFFFFFFFF:08X}"
            stats["disambiguated_names"] += 1
        used_upstream_names.add((ns, up_name))

        if h in COMPAT_JSON_NAME_OVERRIDES:
            json_ns, json_name = COMPAT_JSON_NAME_OVERRIDES[h]
            stats["compat_overrides"] += 1
        else:
            json_ns, json_name = ns, up_name

        if (json_ns, json_name) in used_json_names:
            json_name = f"{json_name}_{h & 0xFFFF:04X}"
            stats["disambiguated_names"] += 1
        used_json_names.add((json_ns, json_name))

        synced.append(
            SyncedNative(
                hash_val=h,
                rva_val=rva,
                upstream_ns=ns,
                upstream_name=up_name,
                json_ns=json_ns,
                json_name=json_name,
                confidence=confidence,
            )
        )

    synced.sort(key=lambda item: (item.json_ns, item.json_name, item.hash_val))
    return synced, stats


def build_native_map_json(entries: list[SyncedNative]) -> str:
    payload = {
        "schema": SCHEMA_ID,
        "build": BUILD_ID,
        "source": (
            "ragetools/vi-natives (rage.tools/#/gta6/natives) + "
            "reditec/SparkIV & reditec/openrage + "
            "VISE 1.0.2.1 handlers.tsv RVA verification"
        ),
        "notes": (
            "GTA VI Xbox Series 1.0.2.1 native hashes, canonical rage.tools names, "
            "and binary-verified handler RVAs generated by scripts/sync-vi-natives.py."
        ),
        "natives": [
            {
                "hash": e.hash_hex,
                "name": e.json_full_name,
                "rva": e.rva_hex,
            }
            for e in entries
        ],
    }
    text = json.dumps(payload, indent=2, ensure_ascii=True) + "\n"
    encoded = text.encode("utf-8")
    if len(encoded) > MAX_NATIVE_MAP_JSON_BYTES:
        raise ValueError(
            f"Generated JSON ({len(encoded)} bytes) exceeds {MAX_NATIVE_MAP_JSON_BYTES} byte limit"
        )
    return text


def validate_catalog(entries: list[SyncedNative]) -> None:
    seen_hashes: set[int] = set()
    seen_names: set[str] = set()
    for e in entries:
        if e.hash_val == 0 or e.rva_val == 0:
            raise ValueError(f"Zero hash or RVA in entry {e}")
        if e.hash_val in seen_hashes:
            raise ValueError(f"Duplicate hash {e.hash_hex}")
        if e.json_full_name in seen_names:
            raise ValueError(f"Duplicate JSON name {e.json_full_name}")
        seen_hashes.add(e.hash_val)
        seen_names.add(e.json_full_name)

    missing = [name for name in REQUIRED_CTEST_NAMES if name not in seen_names]
    if missing:
        raise ValueError(f"Missing required CTest native names: {missing}")


def build_cpp_header(entries: list[SyncedNative]) -> tuple[str, int, int]:
    by_ns: dict[str, list[tuple[str, int, str | None]]] = collections.defaultdict(list)
    used_in_ns: dict[str, set[str]] = collections.defaultdict(set)

    for e in entries:
        ns_ident = sanitize_cpp_identifier(e.upstream_ns)
        name_ident = sanitize_cpp_identifier(e.upstream_name)
        if name_ident in used_in_ns[ns_ident]:
            name_ident = f"{name_ident}_{e.hash_val & 0xFFFF:04X}"
        used_in_ns[ns_ident].add(name_ident)
        by_ns[ns_ident].append((name_ident, e.hash_val, None))

    compat_alias_count = 0
    for e in entries:
        if e.hash_val not in COMPAT_JSON_NAME_OVERRIDES:
            continue
        c_ns, c_name = COMPAT_JSON_NAME_OVERRIDES[e.hash_val]
        ns_ident = sanitize_cpp_identifier(c_ns)
        alias_ident = sanitize_cpp_identifier(c_name)
        if alias_ident in used_in_ns[ns_ident]:
            continue
        used_in_ns[ns_ident].add(alias_ident)
        by_ns[ns_ident].append(
            (alias_ident, e.hash_val, f"VISE compatibility alias for {e.upstream_full_name}")
        )
        compat_alias_count += 1

    sorted_namespaces = sorted(by_ns.keys())
    lines: list[str] = [
        "#pragma once",
        "",
        "// Auto-generated by scripts/sync-vi-natives.py — do not edit manually.",
        f"// Target build : GTA VI {BUILD_ID}",
        f"// Catalog size : {len(entries)} binary-verified natives across {len(sorted_namespaces)} namespaces",
        "// Upstream     : ragetools/vi-natives (https://rage.tools/#/gta6/natives)",
        "//                & reditec (SparkIV / OpenRage) with 1.0.2.1 handler RVA verification",
        "",
        "#include <cstddef>",
        "#include <cstdint>",
        "",
        "namespace vise::natives {",
        "",
        f'inline constexpr const char* kBuild = "{BUILD_ID}";',
        f"inline constexpr std::size_t kNativeCount = {len(entries)}u;",
        f"inline constexpr std::size_t kNamespaceCount = {len(sorted_namespaces)}u;",
        "",
    ]

    for ns in sorted_namespaces:
        lines.append(f"namespace {ns} {{")
        ns_entries = sorted(by_ns[ns], key=lambda item: (item[0], item[1]))
        for ident, hash_val, comment in ns_entries:
            if comment:
                lines.append(
                    f"inline constexpr std::uint64_t {ident} = 0x{hash_val:016X}ULL; // {comment}"
                )
            else:
                lines.append(f"inline constexpr std::uint64_t {ident} = 0x{hash_val:016X}ULL;")
        lines.append(f"}} // namespace {ns}")
        lines.append("")

    lines.append("} // namespace vise::natives")
    lines.append("")
    return "\n".join(lines), len(sorted_namespaces), compat_alias_count


def is_high_confidence(entry: SyncedNative) -> bool:
    return (
        entry.confidence in HIGH_CONFIDENCE_EXACT
        or entry.hash_val in COMPAT_JSON_NAME_OVERRIDES
        or entry.json_full_name in REQUIRED_CTEST_NAMES
    )


def build_luau_definitions(entries: list[SyncedNative]) -> tuple[str, int]:
    ns_groups: dict[str, list[str]] = collections.defaultdict(list)
    autocomplete_set = set(LUAU_AUTOCOMPLETE_NAMESPACES)

    for e in entries:
        if e.json_ns in autocomplete_set and is_high_confidence(e):
            ns_groups[e.json_ns].append(e.json_full_name)

    total_autocomplete = 0
    lines: list[str] = [
        "-- Auto-generated by scripts/sync-vi-natives.py — do not edit manually.",
        "-- VISE Luau Language Server (luau-lsp) global type definitions.",
        f"-- Target build: GTA VI {BUILD_ID} ({len(entries)} binary-verified natives synced with ragetools/vi-natives).",
        "--",
        '-- VS Code setup (.vscode/settings.json):',
        '--   "luau-lsp.types.definitionFiles": ["sdk/luau/vise.d.luau"]',
        "",
        "-- Opaque 16-byte binary native entity/ped/vehicle/object handle returned by",
        "-- 'h' / 'handle' native signatures.",
        "type ViseHandle = string",
        "",
        "-- Common VISE ABI 1.1 native marshaling signatures ('<args>-><rets>').",
        "-- Slot tokens: i32, u32, b/bool, f32, i64, u64, h/handle, v3/vec3.",
        "type ViseNativeSignature =",
        '    | "->"',
        '    | "->b"',
        '    | "->i32"',
        '    | "->u32"',
        '    | "->f32"',
        '    | "->u64"',
        '    | "->h"',
        '    | "->v3"',
        '    | "b->"',
        '    | "i32->"',
        '    | "f32->"',
        '    | "h->"',
        '    | "h->b"',
        '    | "h->i32"',
        '    | "h->f32"',
        '    | "h->v3"',
        '    | "h,b->"',
        '    | "h,b->h"',
        '    | "h,b->v3"',
        '    | "h,i32->"',
        '    | "h,f32->"',
        '    | "h,f32,b->"',
        '    | "h,v3,b,b,b,f32->"',
        '    | "i32,i32,i32,b->"',
        "    | string",
        "",
    ]

    ns_type_names: list[str] = []
    for ns in LUAU_AUTOCOMPLETE_NAMESPACES:
        names = sorted(ns_groups.get(ns, []))
        if not names:
            continue
        total_autocomplete += len(names)
        type_name = f"ViseNative_{ns}"
        ns_type_names.append(type_name)
        lines.append(f"-- High-confidence {ns} natives ({len(names)} entries)")
        lines.append(f"type {type_name} =")
        for n in names:
            lines.append(f'    | "{n}"')
        lines.append("")

    lines.append("-- Autocomplete union of curated high-confidence GTA VI 1.0.2.1 native names.")
    lines.append("type ViseKnownNativeName =")
    for tn in ns_type_names:
        lines.append(f"    | {tn}")
    lines.append("")

    lines.extend(
        [
            "-- Any canonical 'NAMESPACE::NAME' in profiles/natives.1.0.2.1.json or",
            "-- 64-bit hex hash literal ('0x...').",
            "type ViseNativeTarget = ViseKnownNativeName | string",
            "",
            "-- RGBA color table accepted by vise.ui.window({ bg = ... }).",
            "-- Accepts either array form { r, g, b, a? } or keyed form { r = ..., g = ..., b = ..., a = ... }.",
            "type ViseUiColor =",
            "    { r: number, g: number, b: number, a: number? }",
            "    | { number }",
            "",
            "-- Named or numeric (0..5) UI style color target for vise.ui.push_color.",
            "type ViseUiColorTarget =",
            '    | "window_bg"',
            '    | "text"',
            '    | "button"',
            '    | "button_hover"',
            '    | "border"',
            '    | "title_bg"',
            "    | number",
            "",
            "-- Optional window geometry, behavior flags, and background color.",
            "type ViseUiWindowOptions = {",
            "    x: number?,",
            "    y: number?,",
            "    w: number?,",
            "    h: number?,",
            "    no_title: boolean?,",
            "    no_resize: boolean?,",
            "    no_move: boolean?,",
            "    no_bg: boolean?,",
            "    auto_resize: boolean?,",
            "    bg: ViseUiColor?,",
            "}",
            "",
            "type ViseNativeApi = {",
            "    -- Returns true when the host exposes the ABI 1.1 native invocation bridge.",
            "    available: () -> boolean,",
            '    -- Resolves a canonical native name to an uppercase "0x%016llX" hex string or nil.',
            "    resolve: (name: ViseNativeTarget) -> string?,",
            "    -- Returns true iff handle is a 16-byte string containing at least one non-zero byte.",
            "    handle_valid: (handle: any) -> boolean,",
            "    -- Invokes a native by canonical name or 64-bit hex hash on an active script tick.",
            "    -- Disallowed during script init or UI callbacks (raises a pcall-catchable error).",
            "    call: (target: ViseNativeTarget, sig: ViseNativeSignature, ...any) -> ...any,",
            "    -- Invokes a typed interface virtual slot through the ABI 1.1 marshaler.",
            "    interface_call: (",
            "        type_id: number,",
            "        method_slot: number,",
            "        sig: ViseNativeSignature,",
            "        ...any",
            "    ) -> ...any,",
            "}",
            "",
            "-- Win32 virtual-key code (0..255) or case-insensitive friendly key name.",
            "type ViseKeyCode =",
            "    | number",
            '    | "A" | "B" | "C" | "D" | "E" | "F" | "G" | "H" | "I" | "J" | "K" | "L" | "M"',
            '    | "N" | "O" | "P" | "Q" | "R" | "S" | "T" | "U" | "V" | "W" | "X" | "Y" | "Z"',
            '    | "0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9"',
            '    | "F1" | "F2" | "F3" | "F4" | "F5" | "F6" | "F7" | "F8" | "F9" | "F10" | "F11" | "F12"',
            '    | "SPACE" | "SHIFT" | "LSHIFT" | "RSHIFT" | "CTRL" | "LCTRL" | "RCTRL"',
            '    | "ALT" | "LALT" | "RALT" | "ENTER" | "ESC" | "TAB" | "BACKSPACE"',
            '    | "UP" | "DOWN" | "LEFT" | "RIGHT" | "HOME" | "END" | "PAGEUP" | "PAGEDOWN"',
            '    | "INSERT" | "DELETE"',
            '    | "NUMPAD0" | "NUMPAD1" | "NUMPAD2" | "NUMPAD3" | "NUMPAD4"',
            '    | "NUMPAD5" | "NUMPAD6" | "NUMPAD7" | "NUMPAD8" | "NUMPAD9"',
            '    | "LMB" | "RMB" | "MMB"',
            "    | string",
            "",
            "type ViseInputApi = {",
            "    -- Polls a Win32 virtual-key code (0..255). Returns false when unavailable or out of range.",
            "    is_key_down: (vk: number) -> boolean,",
            '    -- Polls whether a key (numeric VK 0..255 or friendly name like "F7", "SPACE", "NUMPAD5")',
            "    -- is currently held while the host process is foreground. Returns false offline/Linux/invalid.",
            "    is_down: (vk_or_name: ViseKeyCode) -> boolean,",
            "    -- Rising-edge key press detector (true once per press per script tick).",
            "    -- Accepts numeric VK 0..255 or friendly key name. Returns false offline/Linux/invalid.",
            "    just_pressed: (vk_or_name: ViseKeyCode) -> boolean,",
            "}",
            "",
            "type ViseEventsApi = {",
            "    -- Subscribes to a named cross-script event. Returns a unique subscription token.",
            "    -- Subscriptions are automatically cleaned up when the owning script hot-reloads or unloads.",
            "    on: (name: string, callback: (payload: any) -> ()) -> number,",
            "    -- Unsubscribes a previously registered listener token owned by this script.",
            "    off: (token: number) -> boolean,",
            "    -- Broadcasts a JSON-serializable payload (nil, boolean, finite number, string, or table)",
            "    -- to all active subscribers across loaded scripts. Returns the number of listeners invoked.",
            "    emit: (name: string, payload: any?) -> number,",
            "}",
            "",
            "-- JSON-serializable value persisted by vise.storage.",
            "type ViseStorageValue = boolean | number | string | { [any]: any }",
            "",
            "type ViseStorageApi = {",
            "    -- Reads a persisted value for key from this script's sandboxed KV store, or nil if absent.",
            "    get: (key: string) -> any,",
            "    -- Persists a JSON-serializable value under key (or removes key when value is nil).",
            "    -- Stored atomically in <scripts_dir>/.data/<script_stem>.json (64 KiB cap).",
            "    set: (key: string, value: ViseStorageValue?) -> boolean,",
            "    -- Removes a key from this script's KV store; returns true if the key existed.",
            "    remove: (key: string) -> boolean,",
            "    -- Clears all keys in this script's KV store.",
            "    clear: () -> boolean,",
            "    -- Returns a sorted array of all stored keys for this script.",
            "    keys: () -> { string },",
            "}",
            "",
            "type ViseUiApi = {",
            "    -- Returns true when the host has bound an overlay UI bridge.",
            "    available: () -> boolean,",
            "    -- Registers a render-thread callback invoked while the overlay menu is open (init only).",
            "    on_menu: (callback: () -> ()) -> (),",
            "    -- Registers a render-thread callback invoked every rendered frame (init only).",
            "    on_hud: (callback: () -> ()) -> (),",
            "    -- Opens a floating ImGui window and invokes body while open; always balances end_window.",
            "    window: (title: string, body: () -> (), opts: ViseUiWindowOptions?) -> (),",
            "    -- Renders a line of text inside an active UI callback.",
            "    text: (value: string) -> (),",
            "    -- Renders a clickable button; returns true on the frame it is clicked.",
            "    button: (label: string) -> boolean,",
            "    -- Renders a checkbox; returns (next_checked, changed).",
            "    checkbox: (label: string, checked: boolean) -> (boolean, boolean),",
            "    -- Renders a float slider; returns (next_value, changed).",
            "    slider_float: (",
            "        label: string,",
            "        value: number,",
            "        min_value: number,",
            "        max_value: number",
            "    ) -> (number, boolean),",
            "    -- Renders an integer slider; returns (next_value, changed).",
            "    slider_int: (",
            "        label: string,",
            "        value: number,",
            "        min_value: number,",
            "        max_value: number",
            "    ) -> (number, boolean),",
            "    -- Draws a horizontal separator line.",
            "    separator: () -> (),",
            "    -- Places the next widget on the same horizontal line.",
            "    same_line: () -> (),",
            "    -- Pushes a style color onto the UI color stack (auto-balanced on window exit/error).",
            "    push_color: (",
            "        target: ViseUiColorTarget,",
            "        r: number,",
            "        g: number,",
            "        b: number,",
            "        a: number",
            "    ) -> (),",
            "    -- Pops count (default 1) colors from the UI color stack.",
            "    pop_color: (count: number?) -> (),",
            "    -- Draws a filled screen-space rectangle on the HUD overlay.",
            "    draw_rect: (",
            "        x: number,",
            "        y: number,",
            "        w: number,",
            "        h: number,",
            "        r: number,",
            "        g: number,",
            "        b: number,",
            "        a: number,",
            "        rounding: number?",
            "    ) -> (),",
            "    -- Draws screen-space text on the HUD overlay.",
            "    draw_text: (",
            "        x: number,",
            "        y: number,",
            "        text: string,",
            "        r: number,",
            "        g: number,",
            "        b: number,",
            "        a: number",
            "    ) -> (),",
            "    -- Draws a screen-space line on the HUD overlay.",
            "    draw_line: (",
            "        x1: number,",
            "        y1: number,",
            "        x2: number,",
            "        y2: number,",
            "        r: number,",
            "        g: number,",
            "        b: number,",
            "        a: number,",
            "        thickness: number?",
            "    ) -> (),",
            "}",
            "",
            "type ViseApi = {",
            "    -- Writes a UTF-8 message (max 256 bytes) to the VISE host log sink.",
            "    log: (message: string) -> (),",
            "    -- Registers a coroutine tick handler during script initialization (up to 8 per script).",
            "    on_tick: (callback: (dt_seconds: number) -> ()) -> (),",
            "    -- Yields the current tick handler for 0..60000 ms of positive host tick time.",
            "    wait: (ms: number) -> (),",
            "    -- Computes the case-insensitive ASCII Jenkins One-At-A-Time uint32 hash.",
            "    joaat: (text: string) -> number,",
            "    native: ViseNativeApi,",
            "    input: ViseInputApi,",
            "    events: ViseEventsApi,",
            "    storage: ViseStorageApi,",
            "    ui: ViseUiApi,",
            "}",
            "",
            "-- Yields the current tick handler for 0..60000 ms of positive host tick time.",
            "-- Alias for vise.wait(ms); WAIT(0) yields until the next tick.",
            "declare function WAIT(ms: number): ()",
            "",
            "-- Read-only global VISE runtime API table.",
            "declare vise: ViseApi",
            "",
        ]
    )
    return "\n".join(lines), total_autocomplete


def write_text_lf(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as handle:
        handle.write(content)


def main(argv: list[str]) -> int:
    repo_root = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description="Sync VISE GTA VI 1.0.2.1 natives with ragetools/vi-natives."
    )
    parser.add_argument(
        "--vi-natives",
        type=Path,
        default=Path(r"F:\temp\gta6_re\vi-natives.json"),
        help="Path to ragetools/vi-natives vi-natives.json",
    )
    parser.add_argument(
        "--handlers",
        type=Path,
        default=Path(r"F:\temp\gta6_re\handlers.tsv"),
        help="Path to 1.0.2.1 handlers.tsv with verified handler RVAs",
    )
    parser.add_argument(
        "--out-json",
        type=Path,
        default=repo_root / "profiles" / "natives.1.0.2.1.json",
        help="Output path for vise.native_map.v1 JSON catalog",
    )
    parser.add_argument(
        "--out-hpp",
        type=Path,
        default=repo_root / "sdk" / "include" / "vise_natives.hpp",
        help="Output path for C++20 native hash header",
    )
    parser.add_argument(
        "--out-luau",
        type=Path,
        default=repo_root / "sdk" / "luau" / "vise.d.luau",
        help="Output path for Luau LSP declaration file",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Verify existing output files match generated output without writing.",
    )
    args = parser.parse_args(argv)

    handlers = load_handlers_tsv(args.handlers)
    entries, stats = load_and_crossref(args.vi_natives, handlers)
    validate_catalog(entries)

    json_text = build_native_map_json(entries)
    hpp_text, cpp_ns_count, compat_alias_count = build_cpp_header(entries)
    luau_text, luau_autocomplete_count = build_luau_definitions(entries)

    outputs = [
        (args.out_json, json_text),
        (args.out_hpp, hpp_text),
        (args.out_luau, luau_text),
    ]

    if args.check:
        mismatched = []
        for path, expected in outputs:
            if not path.exists() or path.read_text(encoding="utf-8") != expected:
                mismatched.append(str(path))
        if mismatched:
            print(f"ERROR: Out-of-date generated files: {mismatched}", file=sys.stderr)
            return 1
        print(f"OK: All {len(outputs)} generated files are up to date ({len(entries)} natives).")
        return 0

    for path, content in outputs:
        write_text_lf(path, content)

    print(
        f"Synced {len(entries)} verified 1.0.2.1 natives across {cpp_ns_count} namespaces "
        f"(upstream={stats['upstream_total']}, skipped_not_in_handlers={stats['skipped_not_in_handlers']}, "
        f"rva_mismatches={stats['rva_mismatches']}, disambiguated={stats['disambiguated_names']}, "
        f"compat_overrides={stats['compat_overrides']}, cpp_compat_aliases={compat_alias_count}, "
        f"luau_autocomplete={luau_autocomplete_count})."
    )
    print(f"  JSON : {args.out_json} ({len(json_text.encode('utf-8')):,} bytes)")
    print(f"  C++20: {args.out_hpp} ({len(hpp_text.encode('utf-8')):,} bytes)")
    print(f"  Luau : {args.out_luau} ({len(luau_text.encode('utf-8')):,} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
