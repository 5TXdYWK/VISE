#!/usr/bin/env python3
"""Build and validate static data & assets for the VISE Developer Portal (site/).

Reads:
  - profiles/natives.1.0.2.1.json                       (6,829 binary-verified 1.0.2.1 natives across 58 namespaces)
  - docs/ragetools-pr-patches.json                      (1,051 verified x64 ABI diffs, NOOPs, crash hazards, aliases)
  - docs/re-deep/discovered-unnamed-natives.json        (349 binary-proven unnamed native discoveries)
  - docs/re-deep/scarlett-1.0.2.1-assets.json           (329 verified vehicles + Leonida playable map bounds)
  - docs/re-deep/ecs-components-1.0.2.1.json            (159 fixed-domain + 68 global polymorphic ECS components)
  - docs/re-deep/player-swap-and-mods-1.0.2.1.json      (Jason/Lucia swap, PersChar & 30 vehicle mod slots/parts)
  - docs/re-deep/explosions-radio-weapons-1.0.2.1.json  (69 eExplosionTag, 79 RadioGenre, 45 weapon/damage/fire enums)
  - docs/re-deep/interiors-props-timecycles-1.0.2.1.json (17 timecycles, 39 AnimPostFX, interiors/IPLs & props ABI)
  - plugins/vise-menu/src/trainer.cpp                   (106 verified 32-bit weapon keys)
  - plugins/vise-menu/src/leonida_landmarks.hpp         (27 verified Leonida landmarks)
  - docs/assets/* (and docs/images/* if present)

Writes:
  - site/data/natives-index.json               (compact deterministic JSON native + discovery index)
  - site/data/assets-index.json                (compact vehicles, weapons & Leonida map index, < 250 KiB)
  - site/data/ecs-index.json                   (compact ECS component & struct field index, < 350 KiB)
  - site/data/world-systems.json               (compact Wave-2 world/audio/swap/mods/timecycles/props index, < 250 KiB)
  - site/data/meta.json                        (portal summary metadata & verified counts, < 32 KiB)
  - site/assets/*                              (synchronized showcase imagery)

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
DISCOVERIES_PATH = REPO_ROOT / "docs" / "re-deep" / "discovered-unnamed-natives.json"
ASSETS_RE_PATH = REPO_ROOT / "docs" / "re-deep" / "scarlett-1.0.2.1-assets.json"
ECS_RE_PATH = REPO_ROOT / "docs" / "re-deep" / "ecs-components-1.0.2.1.json"
PLAYER_MODS_RE_PATH = REPO_ROOT / "docs" / "re-deep" / "player-swap-and-mods-1.0.2.1.json"
EXPLOSIONS_RADIO_RE_PATH = REPO_ROOT / "docs" / "re-deep" / "explosions-radio-weapons-1.0.2.1.json"
INTERIORS_PROPS_RE_PATH = REPO_ROOT / "docs" / "re-deep" / "interiors-props-timecycles-1.0.2.1.json"
TRAINER_CPP_PATH = REPO_ROOT / "plugins" / "vise-menu" / "src" / "trainer.cpp"
LANDMARKS_HPP_PATH = REPO_ROOT / "plugins" / "vise-menu" / "src" / "leonida_landmarks.hpp"

SITE_DIR = REPO_ROOT / "site"
DATA_DIR = SITE_DIR / "data"
INDEX_OUT_PATH = DATA_DIR / "natives-index.json"
ASSETS_OUT_PATH = DATA_DIR / "assets-index.json"
ECS_OUT_PATH = DATA_DIR / "ecs-index.json"
WORLD_SYSTEMS_OUT_PATH = DATA_DIR / "world-systems.json"
META_OUT_PATH = DATA_DIR / "meta.json"
ASSETS_OUT_DIR = SITE_DIR / "assets"
ASSET_SOURCE_DIRS = [REPO_ROOT / "docs" / "assets", REPO_ROOT / "docs" / "images"]
IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".webp", ".svg", ".gif"}

MAX_NATIVES_INDEX_BYTES = 2 * 1024 * 1024   # 2 MiB budget
MAX_ASSETS_INDEX_BYTES = 250 * 1024         # 250 KiB budget
MAX_ECS_INDEX_BYTES = 350 * 1024            # 350 KiB budget
MAX_WORLD_SYSTEMS_BYTES = 250 * 1024        # 250 KiB budget
MAX_META_BYTES = 32 * 1024                  # 32 KiB budget
MAX_TOTAL_DATA_BYTES = 2_500_000            # 2.5 MB combined budget

FLAG_OFFICIAL_NAMED = 1 << 0   # Official/non-underscore symbol name
FLAG_UNNAMED_HEX = 1 << 1      # Raw hex/unnamed symbol (_0x..., 0x..., N_0x...)
FLAG_ABI_PATCH = 1 << 2        # Present in docs/ragetools-pr-patches.json patches[]
FLAG_NOOP_STUB = 1 << 3        # noop_or_const_stub category
FLAG_CRASH_HAZARD = 1 << 4     # critical_crash_hazard or overflow/partial return hazard
FLAG_IMPL_ALIAS = 1 << 5       # Member of an impl_aliases shared-implementation group
FLAG_BASELINE_CONF = 1 << 6    # Present in baseline_signature_differs_confirmations[]
FLAG_NEWLY_DISCOVERED = 1 << 7 # Present in docs/re-deep/discovered-unnamed-natives.json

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

PROOF_CHANNEL_ORDER = [
    "BINARY_STRING",
    "EXCLUSIVE_CALLEE",
    "JOAAT32_CONST",
    "VTABLE_MATCH",
    "ECS_FIELD_MATCH",
    "ECS_COMPONENT_ID",
    "GETTER_SETTER_TWIN",
]

VEHICLE_CATEGORIES_ORDERED = [
    ("super", "Super"),
    ("sports", "Sports"),
    ("sports_classics", "Sports Classics"),
    ("muscle", "Muscle"),
    ("coupes", "Coupes"),
    ("sedans", "Sedans"),
    ("compacts", "Compacts"),
    ("suvs", "SUVs"),
    ("off_road", "Off-Road"),
    ("pickups_trucks", "Pickups & Trucks"),
    ("vans", "Vans"),
    ("motorcycles", "Motorcycles"),
    ("bicycles", "Bicycles & Mobility"),
    ("boats_watercraft", "Boats & Watercraft"),
    ("helicopters", "Helicopters"),
    ("planes", "Planes"),
    ("emergency", "Emergency"),
    ("military", "Military"),
    ("commercial", "Commercial"),
    ("industrial", "Industrial"),
    ("service", "Service & Buses"),
    ("utility", "Utility"),
    ("trailers", "Trailers"),
    ("trains", "Trains"),
    ("variants_damage", "Damage Variants"),
]

WEAPON_CATEGORIES_ORDERED = [
    ("weap_cat_pistols", "pistols", "Pistols"),
    ("weap_cat_revolvers", "revolvers", "Revolvers"),
    ("weap_cat_smgs", "smgs", "SMGs"),
    ("weap_cat_shotguns", "shotguns", "Shotguns"),
    ("weap_cat_rifles", "rifles", "Assault & Tactical Rifles"),
    ("weap_cat_snipers", "snipers", "Snipers"),
    ("weap_cat_heavy", "heavy", "Heavy, LMGs & Launchers"),
    ("weap_cat_explosives", "explosives", "Explosives"),
    ("weap_cat_melee", "melee", "Melee"),
    ("weap_cat_tools_sports", "tools_sports", "Tools & Sports"),
]

MAP_REGIONS_ORDERED = [
    ("vice_city", "Vice City & Central"),
    ("vice_keys", "Vice Keys"),
    ("south_coast", "South Coast & Grassrivers"),
    ("north_nw", "Port Gellhorn & Northern Mountains"),
    ("offshore", "Offshore & Deep Ocean"),
    ("sky", "Sky Overlooks"),
]

UNNAMED_HEX_RE = re.compile(r"^(?:_?0[xX][0-9A-Fa-f]{6,}|N_0[xX][0-9A-Fa-f]{6,})$")


def normalize_hex(value: str) -> str:
    s = value.strip()
    if s.lower().startswith("0x"):
        return "0x" + s[2:].upper()
    return s.upper()


def trim_text(text: str, max_len: int) -> str:
    cleaned = " ".join(text.split())
    if len(cleaned) <= max_len:
        return cleaned
    return cleaned[: max_len - 1].rstrip() + "…"


def build_index_payload(
    natives_doc: dict[str, Any],
    patches_doc: dict[str, Any],
    discoveries_doc: dict[str, Any],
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

    # Index binary-proven unnamed native discoveries by normalized 64-bit hash
    proof_channels: list[str] = list(PROOF_CHANNEL_ORDER)
    discoveries_by_hash: dict[str, dict[str, Any]] = {}
    for entry in discoveries_doc.get("discoveries", []):
        h = normalize_hex(entry["hash"])
        discoveries_by_hash[h] = entry
        for ch in entry.get("proof_channels", []):
            if ch not in proof_channels:
                proof_channels.append(ch)
    proof_channel_idx = {ch: idx for idx, ch in enumerate(proof_channels)}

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
        {"n": ns, "c": 0, "p": 0, "h": 0, "z": 0, "d": 0}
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
    discovered_total = 0
    discovered_high = 0
    discovered_medium = 0
    discovered_contradictions = 0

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
        disc = discoveries_by_hash.get(h_norm)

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

        if disc is not None:
            flags |= FLAG_NEWLY_DISCOVERED
            discovered_total += 1
            ns_stat["d"] += 1
            conf = str(disc.get("confidence", "MEDIUM")).upper()
            if conf == "HIGH":
                discovered_high += 1
            else:
                discovered_medium += 1

            ver_status = disc.get("verification_status", "binary_confirmed")
            is_contradict = ver_status != "binary_confirmed"
            if is_contradict:
                discovered_contradictions += 1

            proposed = disc.get("proposed_name") or full_name
            disc_compact: dict[str, Any] = {
                "p": proposed,
                "c": conf,
                "v": "contradicts" if is_contradict else "confirmed",
                "ch": [proof_channel_idx[ch] for ch in disc.get("proof_channels", [])],
            }
            if disc.get("original_handlers_name"):
                disc_compact["on"] = disc["original_handlers_name"]
            prior_name = disc.get("prior_vi_name")
            if prior_name and prior_name != proposed:
                disc_compact["pn"] = prior_name
            if disc.get("abi_sig"):
                disc_compact["as"] = disc["abi_sig"]
            if disc.get("impl_rva"):
                disc_compact["ir"] = normalize_hex(disc["impl_rva"])

            ev_strings = []
            seen_ev: set[str] = set()
            for s in disc.get("evidence_strings", []):
                if isinstance(s, str) and s and s not in seen_ev:
                    seen_ev.add(s)
                    ev_strings.append(trim_text(s, 110))
                if len(ev_strings) >= 6:
                    break
            if ev_strings:
                disc_compact["ev"] = ev_strings

            ecs_tags = sorted({t for t in disc.get("ecs_components", []) if isinstance(t, str) and t})
            if ecs_tags:
                disc_compact["ec"] = ecs_tags

            if disc.get("notes"):
                disc_compact["nt"] = trim_text(str(disc["notes"]), 240)

            entry_obj["d"] = disc_compact

        entry_obj["f"] = flags
        compact_natives.append(entry_obj)

    if discovered_total != len(discoveries_by_hash):
        raise ValueError(
            f"Discovery merge mismatch: matched {discovered_total} of {len(discoveries_by_hash)}"
        )

    summary = patches_doc.get("summary", {})
    binary_info = patches_doc.get("binary", {})

    return {
        "schema": "vise.docs_site_index.v2",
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
            "discovered_total": discovered_total,
            "discovered_high": discovered_high,
            "discovered_medium": discovered_medium,
            "discovered_contradictions": discovered_contradictions,
        },
        "severities": SEVERITY_ORDER,
        "categories": category_list,
        "proof_channels": proof_channels,
        "namespaces": ns_stats,
        "natives": compact_natives,
    }


def parse_weapons_from_trainer_cpp(src_text: str) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    match = re.search(r"kWeaponCatalog\s*=\s*\{\{(.*?)\}\};", src_text, re.S)
    if not match:
        raise ValueError("Could not locate kWeaponCatalog in plugins/vise-menu/src/trainer.cpp")

    raw_rows = re.findall(
        r"\{(0x[0-9A-Fa-f]+)u?,\s*\"([^\"]+)\",\s*\"([^\"]+)\",\s*(\d+)u?\}",
        match.group(1),
    )
    if not raw_rows:
        raise ValueError("Parsed 0 weapons from kWeaponCatalog")

    cat_map: dict[str, tuple[int, str, str]] = {}
    categories: list[dict[str, Any]] = []
    for idx, (raw_id, short_id, label) in enumerate(WEAPON_CATEGORIES_ORDERED):
        cat_map[raw_id] = (idx, short_id, label)
        categories.append({"id": short_id, "label": label, "count": 0})

    items: list[dict[str, Any]] = []
    for raw_key, display_name, raw_cat, ammo_str in raw_rows:
        if raw_cat not in cat_map:
            short_id = raw_cat.replace("weap_cat_", "")
            label = short_id.replace("_", " ").title()
            idx = len(categories)
            cat_map[raw_cat] = (idx, short_id, label)
            categories.append({"id": short_id, "label": label, "count": 0})
        ci = cat_map[raw_cat][0]
        categories[ci]["count"] += 1
        items.append({
            "k": normalize_hex(raw_key),
            "n": display_name,
            "c": ci,
            "a": int(ammo_str),
        })

    return categories, items


def parse_landmarks_from_hpp(src_text: str) -> list[dict[str, Any]]:
    match = re.search(r"kTeleportPresets\s*=\s*\{\{(.*?)\}\};", src_text, re.S)
    if not match:
        raise ValueError("Could not locate kTeleportPresets in plugins/vise-menu/src/leonida_landmarks.hpp")

    pattern = re.compile(
        r"\{\s*\"([^\"]+)\",\s*\"([^\"]+)\",\s*\"([^\"]+)\",\s*\"([^\"]+)\","
        r"\s*([-0-9.]+)f?,\s*([-0-9.]+)f?,\s*([-0-9.]+)f?,\s*([-0-9.]+)f?,\s*(true|false)\s*\}",
        re.S,
    )
    rows = pattern.findall(match.group(1))
    if not rows:
        raise ValueError("Parsed 0 landmarks from kTeleportPresets")

    landmarks: list[dict[str, Any]] = []
    for name, desc, tag, section, x_s, y_s, z_s, _hdg_s, need_g in rows:
        landmarks.append({
            "n": name,
            "desc": desc,
            "tag": tag,
            "r": section,
            "x": round(float(x_s), 3),
            "y": round(float(y_s), 3),
            "z": round(float(z_s), 2),
            "g": 1 if need_g == "true" else 0,
        })
    return landmarks


def build_assets_payload(
    assets_re_doc: dict[str, Any],
    trainer_cpp_text: str,
    landmarks_hpp_text: str,
) -> dict[str, Any]:
    raw_vehicles = assets_re_doc.get("vehicles", {}).get("catalog", [])
    if not isinstance(raw_vehicles, list) or not raw_vehicles:
        raise ValueError("scarlett-1.0.2.1-assets.json contains no vehicles")

    veh_cat_order: dict[str, int] = {}
    veh_categories: list[dict[str, Any]] = []
    for idx, (cid, label) in enumerate(VEHICLE_CATEGORIES_ORDERED):
        veh_cat_order[cid] = idx
        veh_categories.append({"id": cid, "label": label, "count": 0})

    veh_items: list[dict[str, Any]] = []
    binary_verified_count = 0

    for v in raw_vehicles:
        cid = str(v.get("category", "utility"))
        if cid not in veh_cat_order:
            veh_cat_order[cid] = len(veh_categories)
            veh_categories.append({"id": cid, "label": cid.replace("_", " ").title(), "count": 0})
        ci = veh_cat_order[cid]
        veh_categories[ci]["count"] += 1
        is_ver = bool(v.get("binary_verified", False))
        if is_ver:
            binary_verified_count += 1
        veh_items.append({
            "m": str(v["model"]),
            "d": str(v.get("display_name") or v["model"]),
            "c": ci,
            "h": normalize_hex(str(v["mm3_lo64"])),
            "j": normalize_hex(str(v.get("joaat32", "0x00000000"))),
            "v": 1 if is_ver else 0,
        })

    veh_items.sort(key=lambda x: (x["c"], x["d"].lower(), x["m"].lower()))

    weapon_categories, weapon_items = parse_weapons_from_trainer_cpp(trainer_cpp_text)
    landmarks = parse_landmarks_from_hpp(landmarks_hpp_text)

    # Extract playable map XY clamp bounds
    world_bounds_list = assets_re_doc.get("leonida_map_coordinates", {}).get("world_bounds", [])
    playable_bounds = None
    for wb in world_bounds_list:
        if "Playable" in str(wb.get("name", "")):
            playable_bounds = wb
            break
    if playable_bounds is None and world_bounds_list:
        playable_bounds = world_bounds_list[0]

    min_xy = playable_bounds.get("min", [-10156.0, -8574.0]) if playable_bounds else [-10156.0, -8574.0]
    max_xy = playable_bounds.get("max", [4712.0, 10742.0]) if playable_bounds else [4712.0, 10742.0]
    bounds_obj = {
        "min_x": float(min_xy[0]),
        "max_x": float(max_xy[0]),
        "min_y": float(min_xy[1]),
        "max_y": float(max_xy[1]),
        "span_x": round(float(max_xy[0]) - float(min_xy[0]), 1),
        "span_y": round(float(max_xy[1]) - float(min_xy[1]), 1),
        "code_ref_va": normalize_hex(str(playable_bounds.get("code_ref_va", "0x142949508"))) if playable_bounds else "0x142949508",
    }

    region_counts: dict[str, int] = {}
    for lm in landmarks:
        region_counts[lm["r"]] = region_counts.get(lm["r"], 0) + 1
    regions = [
        {"id": rid, "label": label, "count": region_counts.get(rid, 0)}
        for rid, label in MAP_REGIONS_ORDERED
    ]

    return {
        "schema": "vise.docs_site_assets.v1",
        "build": assets_re_doc.get("build", "1.0.2.1"),
        "binary": assets_re_doc.get("binary", {}).get("filename", "game_scarlett_master.exe"),
        "stats": {
            "vehicles": len(veh_items),
            "vehicles_binary_verified": binary_verified_count,
            "vehicle_categories": len(veh_categories),
            "weapons": len(weapon_items),
            "weapon_categories": len(weapon_categories),
            "landmarks": len(landmarks),
        },
        "vehicles": {
            "categories": veh_categories,
            "items": veh_items,
        },
        "weapons": {
            "categories": weapon_categories,
            "items": weapon_items,
        },
        "map": {
            "bounds": bounds_obj,
            "regions": regions,
            "landmarks": landmarks,
        },
    }


def compact_ecs_fields(raw_fields: list[dict[str, Any]], max_fields: int = 32) -> list[list[Any]]:
    sorted_fields = sorted(
        raw_fields,
        key=lambda f: (-int(f.get("native_count", 0)), int(f.get("offset_dec", 0)), str(f.get("path", ""))),
    )
    out: list[list[Any]] = []
    for fld in sorted_fields[:max_fields]:
        sample_natives = [str(n) for n in fld.get("natives", [])[:3]]
        out.append([
            str(fld.get("path", fld.get("offset", ""))),
            str(fld.get("type", "")),
            str(fld.get("access", "")),
            int(fld.get("native_count", 0)),
            str(fld.get("bitmask", "")),
            sample_natives,
        ])
    return out


def build_ecs_payload(ecs_re_doc: dict[str, Any]) -> dict[str, Any]:
    domains_raw = ecs_re_doc.get("domains", {})
    poly_raw = ecs_re_doc.get("polymorphic_components", {})
    summary_raw = ecs_re_doc.get("summary", {})
    arch_raw = ecs_re_doc.get("architecture", {})

    domain_order = ["CVehicleECS", "CPedECS", "CObjectECS", "GlobalECS"]
    domain_idx = {d: idx for idx, d in enumerate(domain_order)}

    domains_meta: list[dict[str, Any]] = []
    components: list[dict[str, Any]] = []

    for dname in ("CVehicleECS", "CPedECS", "CObjectECS"):
        dobj = domains_raw.get(dname, {})
        comps = dobj.get("components", {})
        domains_meta.append({
            "name": dname,
            "domain_id": dobj.get("domain_id"),
            "resolver_rva": normalize_hex(str(dobj.get("resolver_rva", "0x0"))),
            "rtti_hash": normalize_hex(str(dobj.get("rtti_hash", "0x0"))),
            "pools_rva": normalize_hex(str(dobj.get("pools_rva", "0x0"))),
            "index_table_rva": normalize_hex(str(dobj.get("index_table_rva", "0x0"))),
            "domain_tag": normalize_hex(str(dobj.get("domain_tag", "0x0"))),
            "count": len(comps),
        })

        sorted_comps = sorted(
            comps.values(),
            key=lambda c: (int(c.get("component_id", 0)), str(c.get("tag", ""))),
        )
        for c in sorted_comps:
            comp_obj: dict[str, Any] = {
                "t": str(c["tag"]),
                "d": domain_idx[dname],
                "id": int(c.get("component_id", 0)),
                "hx": normalize_hex(str(c.get("component_id_hex", "0x00"))),
                "po": str(c.get("pool_table_offset", "0x0")),
                "g": [normalize_hex(r) for r in c.get("getter_rvas", [])],
                "nc": int(c.get("native_count", 0)),
                "fc": int(c.get("observed_field_count", 0)),
            }
            if c.get("known_name"):
                comp_obj["kn"] = str(c["known_name"])
            if c.get("notes"):
                comp_obj["nt"] = str(c["notes"])
            if c.get("visitor_dispatcher_rvas"):
                comp_obj["v"] = [normalize_hex(r) for r in c["visitor_dispatcher_rvas"]]
            if c.get("pool_index_getter_rvas"):
                comp_obj["pi"] = [normalize_hex(r) for r in c["pool_index_getter_rvas"]]
            if c.get("backing_pool_rvas"):
                comp_obj["bp"] = [normalize_hex(r) for r in c["backing_pool_rvas"]]
            if c.get("namespaces"):
                comp_obj["ns"] = c["namespaces"]

            native_names = sorted({str(n["name"]) for n in c.get("natives", []) if n.get("name")})
            if native_names:
                comp_obj["nv"] = native_names

            fields = compact_ecs_fields(c.get("observed_fields", []), max_fields=24)
            if fields:
                comp_obj["f"] = fields

            components.append(comp_obj)

    poly_reg = arch_raw.get("polymorphic_domain_registry", {})
    domains_meta.append({
        "name": "GlobalECS",
        "domain_id": None,
        "resolver_rva": normalize_hex(str(poly_reg.get("base_rva", "0x0ABBF3B0"))),
        "rtti_hash": "POLYMORPHIC",
        "pools_rva": normalize_hex(str(poly_reg.get("base_rva", "0x0ABBF3B0"))),
        "index_table_rva": str(poly_reg.get("descriptor_stride", "0x238")),
        "domain_tag": "0x38..+0x237",
        "count": len(poly_raw),
    })

    sorted_poly = sorted(
        poly_raw.values(),
        key=lambda c: (int(c.get("global_component_id", 0)), str(c.get("tag", ""))),
    )
    for c in sorted_poly:
        comp_obj = {
            "t": str(c["tag"]),
            "d": domain_idx["GlobalECS"],
            "id": int(c.get("global_component_id", 0)),
            "hx": normalize_hex(str(c.get("global_component_id_hex", "0x00"))),
            "po": str(c.get("domain_desc_map_offset", "0x38")),
            "g": [normalize_hex(r) for r in c.get("getter_rvas", [])],
            "nc": int(c.get("native_count", 0)),
            "fc": int(c.get("observed_field_count", 0)),
        }
        if c.get("known_name"):
            comp_obj["kn"] = str(c["known_name"])
        if c.get("notes"):
            comp_obj["nt"] = str(c["notes"])
        if c.get("dispatcher_rvas"):
            comp_obj["v"] = [normalize_hex(r) for r in c["dispatcher_rvas"]]
        if c.get("namespaces"):
            comp_obj["ns"] = c["namespaces"]

        native_names = sorted({str(n["name"]) for n in c.get("natives", []) if n.get("name")})
        if native_names:
            comp_obj["nv"] = native_names

        fields = compact_ecs_fields(c.get("observed_fields", []), max_fields=24)
        if fields:
            comp_obj["f"] = fields

        components.append(comp_obj)

    named_count = sum(1 for c in components if c.get("kn"))
    with_fields_count = sum(1 for c in components if c.get("fc", 0) > 0)

    return {
        "schema": "vise.docs_site_ecs.v1",
        "build": ecs_re_doc.get("build", "1.0.2.1"),
        "binary": ecs_re_doc.get("binary", "game_scarlett_master.exe"),
        "image_base": normalize_hex(str(ecs_re_doc.get("image_base", "0x140000000"))),
        "architecture": {
            "entity_handle_offset": arch_raw.get("entity_handle_offset", "0x9C"),
            "slot_mask": arch_raw.get("entity_handle_bits", {}).get("slot_index", {}).get("mask", "0x0001FFFF"),
            "domain_mask": arch_raw.get("entity_handle_bits", {}).get("domain_id", {}).get("mask", "0x003E0000"),
            "unattached_sentinel": arch_raw.get("unattached_component_sentinel", "0xFFFF"),
            "unsupported_sentinel": arch_raw.get("unsupported_domain_map_sentinel", "0xFF"),
            "registry_base_rva": normalize_hex(str(poly_reg.get("base_rva", "0x0ABBF3B0"))),
            "descriptor_stride": str(poly_reg.get("descriptor_stride", "0x238")),
        },
        "summary": {
            "total_components": len(components),
            "fixed_domain_unique": int(summary_raw.get("fixed_domain_unique_components", 0)),
            "global_polymorphic_unique": int(summary_raw.get("polymorphic_unique_global_ids", 0)),
            "natives_touching_ecs": int(summary_raw.get("natives_touching_ecs", 0)),
            "fixed_getter_rvas": int(summary_raw.get("fixed_domain_total_getter_rvas", 0)),
            "polymorphic_rvas": int(summary_raw.get("polymorphic_total_rvas", 0)),
            "observed_struct_fields": int(summary_raw.get("total_observed_struct_fields", 0)),
            "named_components": named_count,
            "with_fields": with_fields_count,
        },
        "domains": domains_meta,
        "components": components,
    }


def _format_native_args(raw_args: Any) -> str:
    if not raw_args:
        return "void"
    parts: list[str] = []
    for item in raw_args:
        if isinstance(item, str):
            parts.append(item)
        elif isinstance(item, dict):
            off = item.get("offset", "")
            ty = item.get("type", "")
            nm = item.get("name", "")
            seg = f"{off} {ty} {nm}".strip()
            parts.append(seg)
    return ", ".join(parts) if parts else "void"


def _compact_wave2_native(
    entry: dict[str, Any],
    group: str,
    status_override: str | None = None,
) -> dict[str, Any]:
    raw_status = status_override or entry.get("status") or entry.get("layer") or "live"
    status_str = str(raw_status)
    ret_str = str(entry.get("return_type") or entry.get("return") or "void")

    args_text = ""
    if "script_cells" in entry:
        args_text = _format_native_args(entry.get("script_cells"))
    elif "args" in entry:
        args_text = _format_native_args(entry.get("args"))
    elif "cells" in entry:
        args_text = f"{entry['cells']} cells"

    notes = entry.get("abi_notes") or entry.get("notes") or ""
    thread_safety = entry.get("thread_safety") or ""

    # Detect ABI warning badge category
    warn = ""
    st_upper = status_str.upper()
    notes_upper = f"{notes} {thread_safety}".upper()
    if "DEAD" in st_upper or "NOOP" in st_upper:
        warn = "dead_stub"
    elif "EVENT_0X24A" in st_upper or "MISNAMED" in st_upper:
        warn = "misnamed_or_event"
    elif "UNREAD" in notes_upper or "NEVER -1" in args_text.upper() or "VMOVUPS" in notes_upper or "OVERFLOW" in notes_upper:
        warn = "crash_trap"
    elif "NOT RENDER-THREAD SAFE" in notes_upper or "REQUIRES_SCRTHREAD" in st_upper:
        warn = "thread_trap"
    elif "ABI BREAK" in notes_upper or "64-BIT" in notes_upper or "MM3-64" in notes_upper:
        warn = "abi_note"

    obj: dict[str, Any] = {
        "n": str(entry["name"]),
        "h": normalize_hex(str(entry["hash"])),
        "sr": normalize_hex(str(entry.get("stub_rva", "0x0"))),
        "ir": normalize_hex(str(entry.get("impl_rva", "0x0"))),
        "g": group,
        "st": status_str,
        "rt": ret_str,
    }
    if args_text:
        obj["ag"] = trim_text(args_text, 220)
    if notes:
        obj["nt"] = trim_text(str(notes), 260)
    if thread_safety:
        obj["ts"] = trim_text(str(thread_safety), 180)
    if warn:
        obj["w"] = warn
    return obj


def build_world_systems_payload(
    player_mods_doc: dict[str, Any],
    explosions_radio_doc: dict[str, Any],
    interiors_props_doc: dict[str, Any],
) -> dict[str, Any]:
    # --- 1. Explosions, Radio & Weapon Enums ---
    exp_raw = explosions_radio_doc.get("explosions", {})
    exp_tags = [
        {
            "id": int(t["id"]),
            "n": t.get("name"),
            "st": str(t.get("status", "BINARY_HASH_ONLY")),
            "hl": normalize_hex(str(t["joaat32_lower"])),
            "hc": normalize_hex(str(t["joaat32_case_sensitive"])),
            "er": normalize_hex(str(t.get("par_enum_entry_rva", "0x0"))),
        }
        for t in sorted(exp_raw.get("tags", []), key=lambda x: int(x["id"]))
    ]
    exp_natives = [_compact_wave2_native(n, "explosion") for n in exp_raw.get("natives", [])]

    radio_raw = explosions_radio_doc.get("radio", {})
    genre_raw = radio_raw.get("radio_genre_enum", {})
    radio_genres = [
        {
            "i": int(g["index"]),
            "n": g.get("name"),
            "st": str(g.get("status", "BINARY_HASH_ONLY")),
            "hl": normalize_hex(str(g["joaat32_lower"])),
            "hc": normalize_hex(str(g["joaat32_case_sensitive"])),
        }
        for g in sorted(genre_raw.get("entries", []), key=lambda x: int(x["index"]))
    ]
    radio_stations = [
        {
            "n": str(s["name"]),
            "h": str(s["joaat32_lower"]),
            "pf": trim_text(str(s.get("proof", "")), 240),
        }
        for s in radio_raw.get("binary_verified_station_identifiers", [])
    ]
    radio_natives = [_compact_wave2_native(n, "radio") for n in radio_raw.get("natives", [])]

    weap_raw = explosions_radio_doc.get("weapons_and_ammo", {})
    weap_enums_raw = weap_raw.get("enums", {})
    weap_enums: dict[str, dict[str, Any]] = {}
    for enum_key in ("eWeaponAttachPoint", "eDamageType", "eFireType"):
        ed = weap_enums_raw.get(enum_key, {})
        entries = [
            {
                "i": int(e["index"]),
                "v": int(e["value"]),
                "n": e.get("name"),
                "st": str(e.get("status", "BINARY_HASH_ONLY")),
                "hc": normalize_hex(str(e["joaat32_case_sensitive"])),
            }
            for e in sorted(ed.get("entries", []), key=lambda x: int(x["index"]))
        ]
        weap_enums[enum_key] = {
            "count": len(entries),
            "rva": normalize_hex(str(ed.get("values_table_rva", "0x0"))),
            "entries": entries,
        }

    weap_verified_hashes = [
        {
            "n": str(w["name"]),
            "h": normalize_hex(str(w["joaat32_lower"])),
            "cnt": int(w.get("text_imm_count", 0)),
            "fn": normalize_hex(str(w.get("example_fn_rva", "0x0"))),
        }
        for w in weap_raw.get("binary_verified_weapon_hashes", [])
    ]
    weap_verified_groups = [
        {
            "n": str(w["name"]),
            "h": normalize_hex(str(w["joaat32_lower"])),
            "sw": w.get("switch_index_0x0049F170"),
            "cnt": int(w.get("text_imm_count", 0)),
        }
        for w in weap_raw.get("binary_verified_weapon_groups", [])
    ]
    weap_natives = [_compact_wave2_native(n, "weapon") for n in weap_raw.get("natives", [])]

    # --- 2. Player Swap (Jason <-> Lucia), PersChar & Vehicle Mods ---
    ps_raw = player_mods_doc.get("player_swap_and_perschar", {})
    protagonists = [
        {
            "n": str(p["name"]),
            "sn": str(p["short_name"]),
            "ph": normalize_hex(str(p["perschar_hash"])),
            "sj": normalize_hex(str(p["short_name_joaat32"])),
            "slot": normalize_hex(str(p["story_slot_id"])),
            "sh": normalize_hex(str(p["secondary_hash"])),
            "m64": normalize_hex(str(p["mm3_lo64"])),
            "pf": [normalize_hex(x) for x in p.get("binary_proof", [])],
        }
        for p in ps_raw.get("protagonists", [])
    ]

    player_traps: list[dict[str, Any]] = [
        {
            "sev": "dead_stub",
            "title": "PLAYER::SET_PLAYER_MODEL — Dead Write-Only Queue",
            "native": "PLAYER::SET_PLAYER_MODEL",
            "hash": "0x895CEAF912BFC7FF",
            "detail": (
                "Enqueues into a write-only buffer that is NEVER drained in 1.0.2.1; "
                "does NOT swap the player ped. Use PLAYER::_CHANGE_PLAYER_TO_PED or "
                "PLAYER::_CHANGE_PLAYER_PERSCHAR_ASYNC instead."
            ),
        },
    ]
    for corr in ps_raw.get("critical_corrections", []):
        nat = str(corr["native"])
        finding = str(corr["finding"])
        sev = "crash_trap" if "CRASH" in finding.upper() else (
            "misnamed_or_event" if "DOES NOT INVOKE" in finding.upper() else "abi_note"
        )
        player_traps.append({
            "sev": sev,
            "title": nat,
            "native": nat,
            "hash": normalize_hex(str(corr["hash"])),
            "detail": trim_text(finding, 320),
        })

    player_natives = [_compact_wave2_native(n, "player_swap") for n in ps_raw.get("player_natives", [])]
    perschar_natives = [_compact_wave2_native(n, "perschar") for n in ps_raw.get("perschar_natives", [])]

    vm_raw = player_mods_doc.get("vehicle_mod_system", {})
    mod_slots = [
        {
            "h": normalize_hex(str(s["hash"])),
            "n": s.get("name"),
            "cr": 1 if s.get("cracked") else 0,
            "rl": str(s.get("role", "")) if s.get("role") else "",
            "pf": [str(x) for x in s.get("proof", [])[:4]],
        }
        for s in vm_raw.get("binary_verified_mod_slots_and_categories", [])
    ]
    mod_parts = [
        {
            "h": normalize_hex(str(p["hash"])),
            "n": p.get("name"),
            "sl": p.get("slot") or "",
            "cr": 1 if p.get("cracked") else 0,
            "ti": p.get("tier"),
            "fm": str(p.get("flag_mask", "")) if p.get("flag_mask") else "",
            "pf": [str(x) for x in p.get("proof", [])[:4]],
        }
        for p in vm_raw.get("binary_verified_mod_parts", [])
    ]
    mod_natives = [_compact_wave2_native(n, "vehicle_mod") for n in vm_raw.get("mod_natives", [])]

    ped_raw = player_mods_doc.get("ped_model_discovery_and_enumeration", {})
    ped_models = [
        {
            "lb": str(m.get("label", "")),
            "n": str(m["name"]),
            "m64": normalize_hex(str(m["mm3_lo64"])),
            "rl": str(m.get("role", "")),
            "pf": trim_text(str(m.get("proof", "")), 180),
        }
        for m in ped_raw.get("binary_verified_ped_models", [])
    ]

    # --- 3. Timecycles, AnimPostFX, Interiors/IPLs & Props/PropSets ---
    bin_hashes = interiors_props_doc.get("binary", {}).get("hash_functions", {})
    hash_rules = [
        {
            "alg": "MM3-64",
            "bits": 64,
            "rva": normalize_hex(str(bin_hashes.get("mm3_64", {}).get("rva", "0x04F66DE0"))),
            "disp": normalize_hex(str(bin_hashes.get("mm3_64", {}).get("dispatcher_rva", "0x04F66800"))),
            "formula": str(bin_hashes.get("mm3_64", {}).get("formula", "")),
            "used_for": [str(u) for u in bin_hashes.get("mm3_64", {}).get("used_for", [])],
        },
        {
            "alg": "JOAAT32",
            "bits": 32,
            "rva": normalize_hex(str(bin_hashes.get("joaat32", {}).get("rva", "0x04FC21D0"))),
            "disp": normalize_hex(str(bin_hashes.get("joaat32", {}).get("dispatcher_rva", "0x04FC2180"))),
            "formula": "Jenkins one-at-a-time 32-bit lowercase hash",
            "used_for": [str(u) for u in bin_hashes.get("joaat32", {}).get("used_for", [])],
        },
    ]

    tc_raw = interiors_props_doc.get("timecycles_and_postfx", {})
    timecycles = [
        {
            "h": normalize_hex(str(t["joaat32"])),
            "n": t.get("resolved_name"),
            "rc": int(t.get("ref_count", 0)),
            "rl": trim_text(str(t.get("binary_role", "")), 200),
            "xr": [f"{x.get('api', '')}@{normalize_hex(str(x.get('call_rva', '0x0')))}" for x in t.get("xrefs", [])[:3]],
        }
        for t in tc_raw.get("binary_verified_timecycle_hashes", [])
    ]

    animpostfx = [
        {
            "h": normalize_hex(str(fx["joaat32"])),
            "n": fx.get("resolved_name"),
            "cf": fx.get("preimage_confidence") or "",
            "rc": int(fx.get("ref_count", 0)),
            "rl": trim_text(str(fx.get("binary_role", "")), 200),
            "xr": [f"{x.get('api', '')}@{normalize_hex(str(x.get('call_rva', '0x0')))}" for x in fx.get("xrefs", [])[:3]],
        }
        for fx in tc_raw.get("binary_verified_animpostfx_stack_hashes", [])
    ]
    animpostfx_inputs = [
        {"h": normalize_hex(str(x["joaat32"])), "rc": int(x.get("ref_count", 0))}
        for x in tc_raw.get("binary_verified_animpostfx_getstack_inputs", [])
    ]
    animpostfx_tags = [
        {"h": normalize_hex(str(x["joaat32"])), "rc": int(x.get("ref_count", 0))}
        for x in tc_raw.get("binary_verified_animpostfx_tags", [])
    ]

    tc_natives = [_compact_wave2_native(n, "timecycle") for n in tc_raw.get("timecycle_natives", [])]
    fx_natives = [_compact_wave2_native(n, "animpostfx") for n in tc_raw.get("animpostfx_and_vision_natives", [])]

    ipl_raw = interiors_props_doc.get("ipls_and_interiors", {})
    ipl_sum = ipl_raw.get("summary", {})
    ipl_contradictions = [
        {
            "n": str(c["native"]),
            "h": normalize_hex(str(c["hash"])),
            "sr": normalize_hex(str(c.get("stub_rva", "0x0"))),
            "detail": trim_text(str(c.get("actual_behavior", "")), 240),
        }
        for c in ipl_sum.get("upstream_naming_contradictions", [])
    ]
    ipl_entity_sets = [
        {
            "h": normalize_hex(str(es["joaat32"])),
            "rva": normalize_hex(str(es.get("rdata_rva", "0x0"))),
            "fn": normalize_hex(str(es.get("func_rva", "0x0"))),
            "si": int(es.get("state_index", 0)),
            "nt": trim_text(str(es.get("notes", "")), 200),
        }
        for es in ipl_raw.get("binary_verified_interior_entity_sets", [])
    ]
    ipl_natives = [_compact_wave2_native(n, "ipl") for n in ipl_raw.get("ipl_natives", [])]
    interior_natives = [_compact_wave2_native(n, "interior") for n in ipl_raw.get("interior_natives", [])]

    props_raw = interiors_props_doc.get("props_and_objects", {})
    props_sum = props_raw.get("summary", {})
    props_warnings = [trim_text(str(w), 280) for w in props_sum.get("critical_abi_warnings", [])]
    props_arch_raw = props_raw.get("binary_verified_props_and_archetypes", {})
    verified_props: list[dict[str, Any]] = []
    for sp in props_arch_raw.get("spawnable_props", []):
        verified_props.append({
            "kind": "spawnable_prop",
            "n": str(sp["name"]),
            "m64": normalize_hex(str(sp["mm3_64"])),
            "j32": normalize_hex(str(sp["joaat32"])),
            "cat": str(sp.get("category", "")),
            "pf": trim_text(str(sp.get("binary_proof", "")), 200),
        })
    for bl in props_arch_raw.get("batchlod_heavy_equipment_archetypes", []):
        verified_props.append({
            "kind": "batchlod_archetype",
            "n": str(bl["name"]),
            "m64": normalize_hex(str(bl["mm3_64"])),
            "j32": normalize_hex(str(bl["joaat32"])),
            "cat": str(bl.get("category", "")),
            "pf": trim_text(str(bl.get("binary_proof", "")), 200),
        })
    for hc in props_arch_raw.get("hardcoded_unhashed_cmodelinfo_lookups", []):
        verified_props.append({
            "kind": "unhashed_lookup",
            "n": hc.get("resolved_name") or "(unhashed CModelInfo lookup)",
            "m64": normalize_hex(str(hc["mm3_64"])),
            "j32": "",
            "cat": "cmodelinfo_mm3_64",
            "pf": trim_text(str(hc.get("binary_proof", "")), 200),
        })
    for pk in props_arch_raw.get("propset_metadata_keys", []):
        verified_props.append({
            "kind": "propset_key",
            "n": str(pk["name"]),
            "m64": normalize_hex(str(pk["mm3_64"])),
            "j32": normalize_hex(str(pk["joaat32"])),
            "cat": "propset_metadata",
            "pf": trim_text(str(pk.get("role", "")), 200),
        })

    object_natives = [_compact_wave2_native(n, "object") for n in props_raw.get("object_natives", [])]
    propset_natives = [_compact_wave2_native(n, "propset") for n in props_raw.get("propset_natives", [])]

    world_traps: list[dict[str, Any]] = []
    for idx, w in enumerate(props_warnings):
        sev = "crash_trap" if ("UNREAD" in w.upper() or "OVERFLOW" in w.upper() or "NOT RENDER-THREAD" in w.upper()) else "hash_width"
        world_traps.append({
            "sev": sev,
            "title": f"Props / Object ABI Trap #{idx + 1}",
            "detail": w,
        })
    for c in ipl_contradictions:
        world_traps.append({
            "sev": "misnamed_or_event",
            "title": f"Misnamed Upstream Native: {c['n']}",
            "native": c["n"],
            "hash": c["h"],
            "detail": c["detail"],
        })
    for ns_stub in ipl_sum.get("noop_stubs", []):
        world_traps.append({
            "sev": "dead_stub",
            "title": "NOOP Stub (Interior)",
            "detail": str(ns_stub),
        })

    weapon_enum_total = sum(v["count"] for v in weap_enums.values())
    animpostfx_resolved = sum(1 for x in animpostfx if x.get("n"))
    mod_slots_cracked = sum(1 for x in mod_slots if x["cr"])
    mod_parts_cracked = sum(1 for x in mod_parts if x["cr"])
    all_wave2_natives_count = (
        len(exp_natives) + len(radio_natives) + len(weap_natives)
        + len(player_natives) + len(perschar_natives) + len(mod_natives)
        + len(tc_natives) + len(fx_natives) + len(ipl_natives)
        + len(interior_natives) + len(object_natives) + len(propset_natives)
    )

    return {
        "schema": "vise.docs_site_world_systems.v1",
        "build": player_mods_doc.get("build", "1.0.2.1"),
        "binary": player_mods_doc.get("binary", {}).get("filename", "game_scarlett_master.exe"),
        "stats": {
            "explosion_tags": len(exp_tags),
            "explosion_dual_verified": int(exp_raw.get("dual_hash_verified_count", 0)),
            "explosion_hash_only": int(exp_raw.get("hash_only_count", 0)),
            "radio_genres": len(radio_genres),
            "radio_dual_verified": int(genre_raw.get("dual_hash_verified_count", 0)),
            "radio_hash_only": int(genre_raw.get("hash_only_count", 0)),
            "weapon_attach_points": weap_enums["eWeaponAttachPoint"]["count"],
            "damage_types": weap_enums["eDamageType"]["count"],
            "fire_types": weap_enums["eFireType"]["count"],
            "weapon_enum_entries": weapon_enum_total,
            "protagonists": len(protagonists),
            "player_swap_natives": len(player_natives),
            "perschar_natives": len(perschar_natives),
            "vehicle_mod_slots": len(mod_slots),
            "vehicle_mod_slots_cracked": mod_slots_cracked,
            "vehicle_mod_parts": len(mod_parts),
            "vehicle_mod_parts_cracked": mod_parts_cracked,
            "vehicle_mods_total": len(mod_slots) + len(mod_parts),
            "vehicle_mod_natives": len(mod_natives),
            "ped_models_verified": len(ped_models),
            "timecycle_hashes": len(timecycles),
            "animpostfx_stack_hashes": len(animpostfx),
            "animpostfx_resolved": animpostfx_resolved,
            "animpostfx_getstack_inputs": len(animpostfx_inputs),
            "animpostfx_tags": len(animpostfx_tags),
            "timecycle_natives": len(tc_natives),
            "postfx_natives": len(fx_natives),
            "ipl_natives": len(ipl_natives),
            "interior_natives": len(interior_natives),
            "object_natives": len(object_natives),
            "propset_natives": len(propset_natives),
            "verified_props_archetypes": len(verified_props),
            "total_world_natives": all_wave2_natives_count,
        },
        "explosions_audio": {
            "explosions": {
                "valid_range": exp_raw.get("valid_id_range", [-1, 67]),
                "par_enum_rva": normalize_hex(str(exp_raw.get("par_enum_values_rva", "0x061FA8F0"))),
                "hash_table_rva": normalize_hex(str(exp_raw.get("lower_hash_table_rva", "0x061FC9D0"))),
                "bounds_proof": trim_text(str(exp_raw.get("bounds_check_proof", "")), 220),
                "migration_warning": trim_text(str(exp_raw.get("gtav_migration_warning", "")), 320),
                "tags": exp_tags,
                "natives": exp_natives,
            },
            "radio": {
                "arch": trim_text(str(radio_raw.get("architecture_summary", "")), 320),
                "enum_recipe": trim_text(str(radio_raw.get("runtime_enumeration_recipe", "")), 320),
                "genre_enum_rva": normalize_hex(str(genre_raw.get("values_table_rva", "0x061D8A10"))),
                "stations": radio_stations,
                "genres": radio_genres,
                "natives": radio_natives,
            },
            "weapons": {
                "arch": trim_text(str(weap_raw.get("architecture_summary", "")), 320),
                "recipes": {k: trim_text(str(v), 240) for k, v in weap_raw.get("runtime_enumeration_recipes", {}).items()},
                "enums": weap_enums,
                "verified_hashes": weap_verified_hashes,
                "verified_groups": weap_verified_groups,
                "natives": weap_natives,
            },
        },
        "player_mods": {
            "protagonists": protagonists,
            "traps": player_traps,
            "player_natives": player_natives,
            "perschar_natives": perschar_natives,
            "mod_slots": mod_slots,
            "mod_parts": mod_parts,
            "mod_natives": mod_natives,
            "ped_models": ped_models,
            "mod_hash_alg": str(player_mods_doc.get("binary", {}).get("mod_and_perschar_hash_algorithm", "JOAAT32")),
            "model_hash_alg": str(player_mods_doc.get("binary", {}).get("model_hash_algorithm", "MM3-64")),
        },
        "timecycles_props": {
            "hash_rules": hash_rules,
            "traps": world_traps,
            "classic_tc_removed": [str(x) for x in tc_raw.get("summary", {}).get("classic_string_natives_removed", [])],
            "timecycles": timecycles,
            "animpostfx": animpostfx,
            "animpostfx_inputs": animpostfx_inputs,
            "animpostfx_tags": animpostfx_tags,
            "timecycle_natives": tc_natives,
            "postfx_natives": fx_natives,
            "interiors": {
                "ipl_hash_alg": str(ipl_sum.get("ipl_hash_algorithm", "")),
                "mlo_hash_alg": str(ipl_sum.get("interior_mlo_name_hash_algorithm", "")),
                "entity_set_alg": str(ipl_sum.get("interior_entity_set_hash_algorithm", "")),
                "refresh_removed": bool(ipl_sum.get("refresh_interior_removed", True)),
                "coordinates_note": trim_text(str(ipl_raw.get("coordinates_note", "")), 260),
                "entity_sets": ipl_entity_sets,
                "ipl_natives": ipl_natives,
                "interior_natives": interior_natives,
            },
            "props": {
                "model_hash_alg": str(props_sum.get("object_model_hash_algorithm", "")),
                "propset_hash_alg": str(props_sum.get("propset_hash_algorithm", "")),
                "verified_items": verified_props,
                "object_natives": object_natives,
                "propset_natives": propset_natives,
            },
        },
    }


def build_meta_payload(
    natives_payload: dict[str, Any],
    assets_payload: dict[str, Any],
    ecs_payload: dict[str, Any],
    world_payload: dict[str, Any],
) -> dict[str, Any]:
    return {
        "schema": "vise.docs_site_meta.v1",
        "build": natives_payload.get("build", "1.0.2.1"),
        "binary": natives_payload.get("binary", "game_scarlett_master.exe"),
        "image_base": natives_payload.get("image_base", "0x140000000"),
        "natives": natives_payload["stats"],
        "assets": assets_payload["stats"],
        "ecs": ecs_payload["summary"],
        "world_systems": world_payload["stats"],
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


def serialize_compact(payload: dict[str, Any]) -> bytes:
    return (json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")


def run_build(check_only: bool) -> int:
    required_inputs = [
        ("native catalog", NATIVES_PATH),
        ("ABI patches catalog", PATCHES_PATH),
        ("unnamed native discoveries", DISCOVERIES_PATH),
        ("Scarlett RE assets catalog", ASSETS_RE_PATH),
        ("ECS components catalog", ECS_RE_PATH),
        ("player swap & vehicle mods catalog", PLAYER_MODS_RE_PATH),
        ("explosions, radio & weapon enums catalog", EXPLOSIONS_RADIO_RE_PATH),
        ("interiors, props & timecycles catalog", INTERIORS_PROPS_RE_PATH),
        ("trainer weapon catalog", TRAINER_CPP_PATH),
        ("Leonida landmarks catalog", LANDMARKS_HPP_PATH),
    ]
    for label, path in required_inputs:
        if not path.is_file():
            print(f"ERROR: Missing {label}: {path}", file=sys.stderr)
            return 1

    natives_doc = json.loads(NATIVES_PATH.read_text(encoding="utf-8"))
    patches_doc = json.loads(PATCHES_PATH.read_text(encoding="utf-8"))
    discoveries_doc = json.loads(DISCOVERIES_PATH.read_text(encoding="utf-8"))
    assets_re_doc = json.loads(ASSETS_RE_PATH.read_text(encoding="utf-8"))
    ecs_re_doc = json.loads(ECS_RE_PATH.read_text(encoding="utf-8"))
    player_mods_doc = json.loads(PLAYER_MODS_RE_PATH.read_text(encoding="utf-8"))
    explosions_radio_doc = json.loads(EXPLOSIONS_RADIO_RE_PATH.read_text(encoding="utf-8"))
    interiors_props_doc = json.loads(INTERIORS_PROPS_RE_PATH.read_text(encoding="utf-8"))
    trainer_cpp_text = TRAINER_CPP_PATH.read_text(encoding="utf-8")
    landmarks_hpp_text = LANDMARKS_HPP_PATH.read_text(encoding="utf-8")

    natives_payload = build_index_payload(natives_doc, patches_doc, discoveries_doc)
    assets_payload = build_assets_payload(assets_re_doc, trainer_cpp_text, landmarks_hpp_text)
    ecs_payload = build_ecs_payload(ecs_re_doc)
    world_payload = build_world_systems_payload(
        player_mods_doc, explosions_radio_doc, interiors_props_doc
    )
    meta_payload = build_meta_payload(
        natives_payload, assets_payload, ecs_payload, world_payload
    )

    natives_bytes = serialize_compact(natives_payload)
    assets_bytes = serialize_compact(assets_payload)
    ecs_bytes = serialize_compact(ecs_payload)
    world_bytes = serialize_compact(world_payload)
    meta_bytes = serialize_compact(meta_payload)

    budgets = [
        (INDEX_OUT_PATH, natives_bytes, MAX_NATIVES_INDEX_BYTES),
        (ASSETS_OUT_PATH, assets_bytes, MAX_ASSETS_INDEX_BYTES),
        (ECS_OUT_PATH, ecs_bytes, MAX_ECS_INDEX_BYTES),
        (WORLD_SYSTEMS_OUT_PATH, world_bytes, MAX_WORLD_SYSTEMS_BYTES),
        (META_OUT_PATH, meta_bytes, MAX_META_BYTES),
    ]
    for out_path, data_bytes, limit in budgets:
        if len(data_bytes) >= limit:
            print(
                f"ERROR: Generated {out_path.relative_to(REPO_ROOT)} size {len(data_bytes):,} bytes "
                f"exceeds budget ({limit:,} bytes).",
                file=sys.stderr,
            )
            return 1

    total_data_bytes = sum(len(b) for _, b, _ in budgets)
    if total_data_bytes >= MAX_TOTAL_DATA_BYTES:
        print(
            f"ERROR: Combined site/data/*.json size {total_data_bytes:,} bytes exceeds "
            f"budget ({MAX_TOTAL_DATA_BYTES:,} bytes).",
            file=sys.stderr,
        )
        return 1

    source_assets = collect_source_assets()
    errors: list[str] = []

    if check_only:
        for out_path, expected_bytes, _limit in budgets:
            if not out_path.is_file():
                errors.append(f"Missing generated index: {out_path.relative_to(REPO_ROOT)}")
            else:
                existing = out_path.read_bytes().replace(b"\r\n", b"\n")
                if existing != expected_bytes:
                    errors.append(
                        f"Stale index: {out_path.relative_to(REPO_ROOT)} "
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

        nstats = natives_payload["stats"]
        astats = assets_payload["stats"]
        estats = ecs_payload["summary"]
        wstats = world_payload["stats"]
        print(
            f"OK: site/data/*.json verified "
            f"(natives={nstats['total']:,}, discovered={nstats['discovered_total']} "
            f"[{nstats['discovered_high']}H/{nstats['discovered_medium']}M], "
            f"vehicles={astats['vehicles']}, weapons={astats['weapons']}, landmarks={astats['landmarks']}, "
            f"ecs={estats['fixed_domain_unique']}+{estats['global_polymorphic_unique']}, "
            f"world=[exp={wstats['explosion_tags']}, radio={wstats['radio_genres']}, "
            f"weap_enums={wstats['weapon_enum_entries']}, mods={wstats['vehicle_mods_total']}, "
            f"tc={wstats['timecycle_hashes']}, postfx={wstats['animpostfx_stack_hashes']}]; "
            f"sizes: natives={len(natives_bytes) / 1024:.1f} KiB, "
            f"assets={len(assets_bytes) / 1024:.1f} KiB, "
            f"ecs={len(ecs_bytes) / 1024:.1f} KiB, "
            f"world={len(world_bytes) / 1024:.1f} KiB, "
            f"meta={len(meta_bytes) / 1024:.1f} KiB, "
            f"total={total_data_bytes / 1024:.1f} KiB) + "
            f"{len(source_assets)} assets up-to-date."
        )
        return 0

    DATA_DIR.mkdir(parents=True, exist_ok=True)
    for out_path, data_bytes, _limit in budgets:
        out_path.write_bytes(data_bytes)

    ASSETS_OUT_DIR.mkdir(parents=True, exist_ok=True)
    for name, src in sorted(source_assets.items()):
        dst = ASSETS_OUT_DIR / name
        if not dst.is_file() or sha256_bytes(dst.read_bytes()) != sha256_bytes(src.read_bytes()):
            shutil.copy2(src, dst)

    nstats = natives_payload["stats"]
    astats = assets_payload["stats"]
    estats = ecs_payload["summary"]
    wstats = world_payload["stats"]
    print(
        f"Built {INDEX_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{nstats['total']:,} natives across {nstats['namespaces']} namespaces "
        f"({nstats['discovered_total']} newly discovered [{nstats['discovered_high']} HIGH / "
        f"{nstats['discovered_medium']} MEDIUM], {nstats['abi_patches']:,} ABI diffs, "
        f"{nstats['crash_hazards']} crash hazards, {nstats['noops']} NOOPs) "
        f"[{len(natives_bytes) / 1024:.1f} KiB]."
    )
    print(
        f"Built {ASSETS_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{astats['vehicles']} vehicles ({astats['vehicles_binary_verified']} binary-verified across "
        f"{astats['vehicle_categories']} classes), {astats['weapons']} weapons, "
        f"{astats['landmarks']} Leonida landmarks [{len(assets_bytes) / 1024:.1f} KiB]."
    )
    print(
        f"Built {ECS_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{estats['fixed_domain_unique']} fixed-domain + {estats['global_polymorphic_unique']} global "
        f"polymorphic ECS components ({estats['natives_touching_ecs']:,} touching natives, "
        f"{estats['observed_struct_fields']:,} observed fields) [{len(ecs_bytes) / 1024:.1f} KiB]."
    )
    print(
        f"Built {WORLD_SYSTEMS_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"{wstats['explosion_tags']} explosion tags, {wstats['radio_genres']} radio genres, "
        f"{wstats['weapon_enum_entries']} weapon enums, {wstats['vehicle_mods_total']} vehicle mods, "
        f"{wstats['timecycle_hashes']} timecycles, {wstats['animpostfx_stack_hashes']} AnimPostFX stacks, "
        f"{wstats['total_world_natives']} Wave-2 audited natives [{len(world_bytes) / 1024:.1f} KiB]."
    )
    print(
        f"Built {META_OUT_PATH.relative_to(REPO_ROOT)}: "
        f"unified 1.0.2.1 portal metadata [{len(meta_bytes) / 1024:.1f} KiB]."
    )
    print(
        f"Combined site/data/*.json: {total_data_bytes / 1024:.1f} KiB "
        f"(budget: {MAX_TOTAL_DATA_BYTES / 1024:.0f} KiB). "
        f"Synced {len(source_assets)} showcase assets into {ASSETS_OUT_DIR.relative_to(REPO_ROOT)}/."
    )
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build or validate the VISE static portal data indexes and assets."
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="Validate that site/data/*.json and site/assets/ are up to date without writing.",
    )
    args = parser.parse_args()
    return run_build(check_only=args.check)


if __name__ == "__main__":
    raise SystemExit(main())
