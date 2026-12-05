#!/usr/bin/env python3
"""Build and validate static data & assets for the VISE Developer Portal (site/).

Reads:
  - profiles/natives.1.0.2.1.json   (6,829 binary-verified 1.0.2.1 natives across 58 namespaces)
  - docs/ragetools-pr-patches.json  (1,051 verified x64 ABI diffs, NOOPs, crash hazards, aliases)
  - docs/assets/* (and docs/images/* if present)

Writes:
  - site/data/natives-index.json    (compact deterministic JSON index for instant client-side search)
  - site/assets/*                   (synchronized showcase imagery)

Usage:
  python scripts/build-docs-site.py
  python scripts/build-docs-site.py --check
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
NATIVES_PATH = REPO_ROOT / "profiles" / "natives.1.0.2.1.json"
PATCHES_PATH = REPO_ROOT / "docs" / "ragetools-pr-patches.json"
SITE_DIR = REPO_ROOT / "site"
INDEX_OUT_PATH = SITE_DIR / "data" / "natives-index.json"
ASSETS_OUT_DIR = SITE_DIR / "assets"
ASSET_SOURCE_DIRS = [REPO_ROOT / "docs" / "assets", REPO_ROOT / "docs" / "images"]
IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".svg", ".gif"}

MAX_INDEX_BYTES = 2 * 1024 * 1024  # 2 MiB budget

FLAG_OFFICIAL_NAMED = 1 << 0   # Official/non-underscore symbol name
FLAG_UNNAMED_HEX = 1 << 1      # Raw hex/unnamed symbol (_0x..., 0x..., N_0x...)
FLAG_ABI_PATCH = 1 << 2        # Present in docs/ragetools-pr-patches.json patches[]
FLAG_NOOP_STUB = 1 << 3        # noop_or_const_stub category
FLAG_CRASH_HAZARD = 1 << 4     # critical_crash_hazard or overflow/partial return hazard
FLAG_IMPL_ALIAS = 1 << 5       # Member of an impl_aliases shared-implementation group
FLAG_BASELINE_CONF = 1 << 6    # Present in baseline_signature_differs_confirmations[]

CRASH_HAZARD_CATEGORIES = {
    "multi_cell_struct_return",
    "out_ptr_or_split_handle_mismatch",
    "unzeroed_partial_return",
}

SEVERITY_ORDER = [
    "critical_crash_hazard",
    "high_abi_mismatch",
    "medium_behavior_stub",
    "info_any_upgrade",
]

UNNAMED_HEX_RE = re.compile(r"^(?:_?0[xX][0-9A-Fa-f]{6,}|N_0[xX][0-9A-Fa-f]{6,})$")


def normalize_hex(value: str) -> str:
    s = value.strip()
    if s.lower().startswith("0x"):
        return "0x" + s[2:].upper()
    return s.upper()


def build_index_payload(
    natives_doc: dict[str, Any],
    patches_doc: dict[str, Any],
) -> dict[str, Any]:
    raw_natives = natives_doc.get("natives", [])
    if not isinstance(raw_natives, list) or not raw_natives:
        raise ValueError("profiles/natives.1.0.2.1.json contains no natives")

    # Index patches by normalized 64-bit hash
    patches_by_hash: dict[str, dict[str, Any]] = {}
    for entry in patches_doc.get("patches", []):
        patches_by_hash[normalize_hex(entry["hash"])] = entry

    baseline_by_hash: dict[str, dict[str, Any]] = {}
    for entry in patches_doc.get("baseline_signature_differs_confirmations", []):
        baseline_by_hash[normalize_hex(entry["hash"])] = entry

    # Index shared implementation alias groups by hash
    alias_by_hash: dict[str, dict[str, Any]] = {}
    for group in patches_doc.get("impl_aliases", []):
        impl_va = normalize_hex(group.get("final_impl_va", ""))
        members = group.get("natives", [])
        full_names = [f"{m['namespace']}::{m['name']}" for m in members]
        for m in members:
            h = normalize_hex(m["hash"])
            own = f"{m['namespace']}::{m['name']}"
            peers = [n for n in full_names if n != own]
            alias_by_hash[h] = {"va": impl_va, "peers": peers}

    # Build ordered category table from patches summary + actual patch entries
    category_list: list[str] = list(
        patches_doc.get("summary", {}).get("by_category", {}).keys()
    )
    for entry in patches_doc.get("patches", []):
        for cat in entry.get("categories", []):
            if cat not in category_list:
                category_list.append(cat)
    category_idx = {c: idx for idx, c in enumerate(category_list)}
    severity_idx = {s: idx for idx, s in enumerate(SEVERITY_ORDER)}

    # Collect namespaces in sorted order and compute per-namespace stats
    ns_names = sorted({n["name"].split("::", 1)[0] for n in raw_natives})
    ns_idx = {ns: idx for idx, ns in enumerate(ns_names)}
    ns_stats = [
        {"n": ns, "c": 0, "p": 0, "h": 0, "z": 0}
        for ns in ns_names
    ]

    # Sort natives deterministically by (namespace, symbol, hash)
    def sort_key(item: dict[str, Any]) -> tuple[str, str, str]:
        ns, sym = item["name"].split("::", 1)
        return (ns, sym, normalize_hex(item["hash"]))

    sorted_natives = sorted(raw_natives, key=sort_key)

    official_named = 0
    community_named = 0
    unnamed_hex = 0
    abi_patches = 0
    structural_diffs = 0
    any_upgrades = 0
    crash_hazards = 0
    critical_crash = 0
    noops = 0

    compact_natives: list[dict[str, Any]] = []

    for item in sorted_natives:
        full_name: str = item["name"]
        if "::" not in full_name:
            raise ValueError(f"Native name missing namespace separator: {full_name}")
        ns, sym = full_name.split("::", 1)
        h_norm = normalize_hex(item["hash"])
        rva_norm = normalize_hex(item["rva"])

        ni = ns_idx[ns]
        ns_stat = ns_stats[ni]
        ns_stat["c"] += 1

        flags = 0
        is_unnamed = bool(UNNAMED_HEX_RE.match(sym))
        if is_unnamed:
            flags |= FLAG_UNNAMED_HEX
            unnamed_hex += 1
        elif not sym.startswith("_"):
            flags |= FLAG_OFFICIAL_NAMED
            official_named += 1
        else:
            community_named += 1

        patch = patches_by_hash.get(h_norm)
        baseline = baseline_by_hash.get(h_norm)
        alias = alias_by_hash.get(h_norm)

        entry_obj: dict[str, Any] = {
            "i": ni,
            "s": sym,
            "h": h_norm,
            "r": rva_norm,
            "f": flags,
        }

        if patch is not None:
            flags |= FLAG_ABI_PATCH
            abi_patches += 1
            ns_stat["p"] += 1

            sev = patch.get("severity", "")
            cats = patch.get("categories", [])
            if sev == "info_any_upgrade":
                any_upgrades += 1
            else:
                structural_diffs += 1

            if "noop_or_const_stub" in cats:
                flags |= FLAG_NOOP_STUB
                noops += 1
                ns_stat["z"] += 1

            if sev == "critical_crash_hazard":
                critical_crash += 1

            if sev == "critical_crash_hazard" or (set(cats) & CRASH_HAZARD_CATEGORIES):
                flags |= FLAG_CRASH_HAZARD
                crash_hazards += 1
                ns_stat["h"] += 1

            patch_compact: dict[str, Any] = {
                "sv": severity_idx.get(sev, -1),
                "ct": [category_idx[c] for c in cats],
            }
            if patch.get("upstream_sig"):
                patch_compact["us"] = patch["upstream_sig"]
            if patch.get("verified_x64_sig"):
                patch_compact["xs"] = patch["verified_x64_sig"]
            if patch.get("impl_va"):
                patch_compact["va"] = normalize_hex(patch["impl_va"])
            if patch.get("upstream_confidence"):
                patch_compact["uc"] = patch["upstream_confidence"]
            if patch.get("note"):
                patch_compact["nt"] = patch["note"]
            entry_obj["p"] = patch_compact
        elif baseline is not None:
            flags |= FLAG_BASELINE_CONF
            patch_compact = {
                "sv": -1,
                "ct": [],
            }
            if baseline.get("upstream_sig"):
                patch_compact["us"] = baseline["upstream_sig"]
            if baseline.get("verified_x64_sig"):
                patch_compact["xs"] = baseline["verified_x64_sig"]
            if baseline.get("impl_va"):
                patch_compact["va"] = normalize_hex(baseline["impl_va"])
            if baseline.get("upstream_confidence"):
                patch_compact["uc"] = baseline["upstream_confidence"]
            if baseline.get("note"):
                patch_compact["nt"] = baseline["note"]
            entry_obj["p"] = patch_compact

        if alias is not None:
            flags |= FLAG_IMPL_ALIAS
            entry_obj["a"] = alias

        entry_obj["f"] = flags
        compact_natives.append(entry_obj)

    summary = patches_doc.get("summary", {})
    binary_info = patches_doc.get("binary", {})

    return {
        "schema": "vise.docs_site_index.v1",
        "build": natives_doc.get("build", "1.0.2.1"),
        "binary": binary_info.get("name", "game_scarlett_master.exe"),
        "image_base": normalize_hex(binary_info.get("image_base", "0x140000000")),
        "stats": {
            "total": len(compact_natives),
            "namespaces": len(ns_stats),
            "official_named": official_named,
            "community_named": community_named,
            "unnamed_hex": unnamed_hex,
            "abi_patches": abi_patches,
            "structural_diffs": structural_diffs,
            "any_upgrades": any_upgrades,
            "crash_hazards": crash_hazards,
            "critical_crash": critical_crash,
            "noops": noops,
            "impl_alias_groups": summary.get("impl_alias_groups", 0),
            "impl_alias_natives": summary.get("impl_alias_natives", 0),
            "signature_differs_resolved": summary.get("upstream_signature_differs_resolved", 0),
            "baseline_confirmations": summary.get("baseline_signature_differs_confirmations", 0),
        },
        "severities": SEVERITY_ORDER,
        "categories": category_list,
        "namespaces": ns_stats,
        "natives": compact_natives,
    }


def collect_source_assets() -> dict[str, Path]:
    assets: dict[str, Path] = {}
    for src_dir in ASSET_SOURCE_DIRS:
        if not src_dir.is_dir():
            continue
        for p in sorted(src_dir.iterdir()):
            if p.is_file() and p.suffix.lower() in IMAGE_EXTS:
                assets[p.name] = p
    return assets


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def run_build(check_only: bool) -> int:
    if not NATIVES_PATH.is_file():
        print(f"ERROR: Missing native catalog: {NATIVES_PATH}", file=sys.stderr)
        return 1
    if not PATCHES_PATH.is_file():
        print(f"ERROR: Missing ABI patches catalog: {PATCHES_PATH}", file=sys.stderr)
        return 1

    natives_doc = json.loads(NATIVES_PATH.read_text(encoding="utf-8"))
    patches_doc = json.loads(PATCHES_PATH.read_text(encoding="utf-8"))

    payload = build_index_payload(natives_doc, patches_doc)
    serialized = (
        json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + "\n"
    ).encode("utf-8")

    if len(serialized) >= MAX_INDEX_BYTES:
        print(
            f"ERROR: Generated index size {len(serialized):,} bytes exceeds budget "
            f"({MAX_INDEX_BYTES:,} bytes).",
            file=sys.stderr,
        )
        return 1

    source_assets = collect_source_assets()
    errors: list[str] = []

    if check_only:
        if not INDEX_OUT_PATH.is_file():
            errors.append(f"Missing generated index: {INDEX_OUT_PATH.relative_to(REPO_ROOT)}")
        else:
            existing = INDEX_OUT_PATH.read_bytes().replace(b"\r\n", b"\n")
            if existing != serialized:
                errors.append(
                    f"Stale index: {INDEX_OUT_PATH.relative_to(REPO_ROOT)} "
                    "(re-run `python scripts/build-docs-site.py`)"
                )

        for name, src in sorted(source_assets.items()):
            dst = ASSETS_OUT_DIR / name
            if not dst.is_file():
                errors.append(f"Missing synced asset: {dst.relative_to(REPO_ROOT)}")
            elif sha256_bytes(dst.read_bytes()) != sha256_bytes(src.read_bytes()):
                errors.append(
                    f"Stale asset: {dst.relative_to(REPO_ROOT)} differs from {src.relative_to(REPO_ROOT)}"
                )

        for required in ("index.html", "styles.css", "app.js"):
            req_path = SITE_DIR / required
            if not req_path.is_file():
                errors.append(f"Missing portal file: {req_path.relative_to(REPO_ROOT)}")

        if errors:
            for err in errors:
                print(f"CHECK FAILED: {err}", file=sys.stderr)
            return 1

        stats = payload["stats"]
        print(
            f"OK: site/data/natives-index.json verified "
            f"({stats['total']:,} natives, {stats['namespaces']} namespaces, "
            f"{stats['abi_patches']:,} ABI diffs, {stats['crash_hazards']} crash hazards, "
            f"{stats['noops']} NOOPs, {len(serialized) / 1024:.1f} KiB) + "
            f"{len(source_assets)} assets up-to-date."
        )
        return 0

    INDEX_OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    INDEX_OUT_PATH.write_bytes(serialized)

    ASSETS_OUT_DIR.mkdir(parents=True, exist_ok=True)
    for name, src in sorted(source_assets.items()):
        dst = ASSETS_OUT_DIR / name
        if not dst.is_file() or sha256_bytes(dst.read_bytes()) != sha256_bytes(src.read_bytes()):
            shutil.copy2(src, dst)

    stats = payload["stats"]
    print(
        f"Built {INDEX_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{stats['total']:,} natives across {stats['namespaces']} namespaces "
        f"({stats['official_named']:,} official, {stats['community_named']:,} community '_', "
        f"{stats['unnamed_hex']:,} unnamed '_0x', {stats['abi_patches']:,} ABI diffs, "
        f"{stats['crash_hazards']} crash hazards, {stats['noops']} NOOPs) "
        f"[{len(serialized) / 1024:.1f} KiB]."
    )
    print(f"Synced {len(source_assets)} showcase assets into {ASSETS_OUT_DIR.relative_to(REPO_ROOT)}/.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build or validate the VISE static portal data index and assets."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Validate that site/data/natives-index.json and site/assets/ are up to date without writing.",
    )
    args = parser.parse_args()
    return run_build(check_only=args.check)


if __name__ == "__main__":
    raise SystemExit(main())
