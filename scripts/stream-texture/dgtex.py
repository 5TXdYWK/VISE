"""Write DGTX v2 texture files (.dgtex) read by vise-textures.asi.

A .dgtex file is a 512-byte header plus the texture's tiled BC payload. Its action is
either Replace (change the bytes of an existing pool texture) or Add (append a new
texture to a stock pool; the key must sort after the pool's last key and, for sharded
pools such as ttdb_props_1_3.ttpf, satisfy key & shard_n == shard_i).
"""

from __future__ import annotations

import pathlib
import re
import struct
import sys

# Texture names are hashed with VISE's stream-prop rhash (same hashes as the game).
_STREAM_PROP = pathlib.Path(__file__).resolve().parent.parent / "stream-prop"
if str(_STREAM_PROP) not in sys.path:
    sys.path.insert(0, str(_STREAM_PROP))
import rhash  # noqa: E402

HEAD_BYTES = 512
VERSION = 2
REPLACE = 1
ADD = 2


def mm3_64(name: str) -> int:
    return rhash.mm3_64(name)


def joaat(name: str) -> int:
    return rhash.joaat(name)


def pool_rel_from_path(pool_path: pathlib.Path, override: str | None = None) -> str:
    """Relative game path of a stock pool, e.g. data\\ttdb\\props\\ttdb_props_1_3.ttpf."""
    if override:
        rel = override.replace("/", "\\").strip("\\")
    else:
        parts = pathlib.Path(pool_path).resolve().parts
        start = None
        for i in range(len(parts) - 1):
            if parts[i].lower() == "data" and parts[i + 1].lower() == "ttdb":
                start = i
                break
        if start is None:
            raise ValueError(
                f"{pool_path}: cannot tell the game-relative pool path; pass --pool-rel "
                "e.g. data\\ttdb\\props\\ttdb_props_1_3.ttpf"
            )
        rel = "\\".join(parts[start:])
    if not rel or len(rel) > 300 or not rel.isascii():
        raise ValueError(f"bad pool path '{rel}'")
    return rel


def shard_of(pool_rel: str) -> tuple[int, int] | None:
    """(index, count) for sharded pools named *_<index>_<count>.ttpf, else None."""
    match = re.search(r"_(\d+)_(\d+)\.[^.]+$", pathlib.Path(pool_rel).name)
    return (int(match.group(1)), int(match.group(2))) if match else None


def allocate_add_name(base_name: str, pool: dict, pool_rel: str) -> tuple[str, int, int]:
    """Pick the first name (base, base_1, ...) whose key sorts after the pool and fits its shard."""
    taken = set(pool["keys"])
    last_key = pool["keys"][-1]
    shard = shard_of(pool_rel)
    suffix = 0
    while True:
        name = base_name if suffix == 0 else f"{base_name}_{suffix}"
        key = mm3_64(name)
        if key > last_key and key not in taken and (shard is None or (key & shard[1]) == shard[0]):
            return name, key, joaat(name)
        suffix += 1


def write_dgtex(path: pathlib.Path, *, action: int, key: int, record: bytes, align: int,
                pool_rel: str, data: bytes, pieces: list[int]) -> None:
    """Write a DGTX v2 file. `record` is the 16-byte stock template record."""
    if action not in (REPLACE, ADD):
        raise ValueError("unknown action")
    if align not in (4096, 65536):
        raise ValueError("alignment must be 4096 or 65536")
    if len(record) != 16 or len(data) % 4096 != 0 or not (1 <= len(pieces) <= 32):
        raise ValueError("bad .dgtex inputs")
    if sum(pieces) != len(data) or any(piece <= 0 or piece % 4096 for piece in pieces):
        raise ValueError("pieces must be 4 KiB multiples summing to the texture data")
    rel = pool_rel.replace("/", "\\").encode("ascii")
    if not rel or len(rel) > 300:
        raise ValueError("bad pool path for .dgtex")
    rec = bytearray(record)
    address_word = struct.unpack_from("<I", rec, 8)[0] & ~0x1FFFFF
    struct.pack_into("<I", rec, 8, address_word)
    head = bytearray(HEAD_BYTES)
    head[0:4] = b"DGTX"
    struct.pack_into("<IIIQ", head, 4, VERSION, action, align, key)
    head[24:40] = rec
    struct.pack_into("<II", head, 40, len(data), len(pieces))
    struct.pack_into(f"<{len(pieces)}I", head, 48, *pieces)
    struct.pack_into("<H", head, 176, len(rel))
    head[178:178 + len(rel)] = rel
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(bytes(head) + data)


def read_dgtex(path: pathlib.Path) -> dict:
    """Parse a .dgtex file back (used by tests and diagnostics)."""
    raw = pathlib.Path(path).read_bytes()
    if len(raw) < HEAD_BYTES or raw[:4] != b"DGTX":
        raise ValueError("not a .dgtex file")
    version, action, align, key = struct.unpack_from("<IIII", raw, 4)
    key = struct.unpack_from("<Q", raw, 16)[0]
    if version != VERSION:
        raise ValueError(f"unsupported .dgtex version {version}")
    record = raw[24:40]
    size, piece_count = struct.unpack_from("<II", raw, 40)
    pool_len = struct.unpack_from("<H", raw, 176)[0]
    pieces = list(struct.unpack_from(f"<{piece_count}I", raw, 48))
    pool_rel = raw[178:178 + pool_len].decode("ascii")
    data = raw[HEAD_BYTES:]
    if len(data) != size or sum(pieces) != size:
        raise ValueError("damaged .dgtex data")
    return {
        "action": action, "align": align, "key": key, "record": record,
        "pieces": pieces, "pool_rel": pool_rel, "data": data,
    }
