"""
Release Asset & Data Packer for Chronicle of Mount Jangbaek (JBPK v1).

1. assets.pak:
   - Lossless pixel-art PNG optimization (exact <=256-color indexed RGBA palette + tRNS
     with bit-exact pixel verification, plus optimize=True compress_level=9 fallback).
   - Packs all assets/** (PNGs, OGGs, etc.) into a single JBPK v1 binary archive.
2. data.pak:
   - Encodes all data/**/*.json into compact MessagePack binary format (FLAG_MSGPACK).
   - Compresses all data files with raw DEFLATE (wbits=-15, matching raylib sinflate).
   - Encrypts & authenticates every entry with RFC 8439 ChaCha20-Poly1305 AEAD
     (per-entry random 12-byte nonce, AAD = normalized relative path).

Zero extra pip dependencies beyond Pillow (already required by tools/designer_tool.py).
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import shutil
import struct
import sys
import zlib
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from PIL import Image

FLAG_COMPRESSED = 1 << 0
FLAG_ENCRYPTED = 1 << 1
FLAG_MSGPACK = 1 << 2


# ======================================================================
# 1. Pure-Python RFC 8439 ChaCha20-Poly1305 (exact mirror of CryptoAEAD.cpp)
# ======================================================================

def _rotl32(v: int, n: int) -> int:
    return ((v << n) & 0xFFFFFFFF) | (v >> (32 - n))


def _qround(s: List[int], a: int, b: int, c: int, d: int) -> None:
    s[a] = (s[a] + s[b]) & 0xFFFFFFFF; s[d] = _rotl32(s[d] ^ s[a], 16)
    s[c] = (s[c] + s[d]) & 0xFFFFFFFF; s[b] = _rotl32(s[b] ^ s[c], 12)
    s[a] = (s[a] + s[b]) & 0xFFFFFFFF; s[d] = _rotl32(s[d] ^ s[a], 8)
    s[c] = (s[c] + s[d]) & 0xFFFFFFFF; s[b] = _rotl32(s[b] ^ s[c], 7)


def _chacha20_block(key: bytes, counter: int, nonce: bytes) -> bytes:
    state = [
        0x61707865, 0x3320646E, 0x79622D32, 0x6B206574,
        *struct.unpack("<8I", key),
        counter & 0xFFFFFFFF,
        *struct.unpack("<3I", nonce),
    ]
    w = list(state)
    for _ in range(10):
        _qround(w, 0, 4, 8, 12)
        _qround(w, 1, 5, 9, 13)
        _qround(w, 2, 6, 10, 14)
        _qround(w, 3, 7, 11, 15)
        _qround(w, 0, 5, 10, 15)
        _qround(w, 1, 6, 11, 12)
        _qround(w, 2, 7, 8, 13)
        _qround(w, 3, 4, 9, 14)
    return struct.pack("<16I", *(((w[i] + state[i]) & 0xFFFFFFFF) for i in range(16)))


def _chacha20_xor(key: bytes, initial_counter: int, nonce: bytes, data: bytes) -> bytes:
    out = bytearray(len(data))
    counter = initial_counter
    mv = memoryview(data)
    for off in range(0, len(data), 64):
        blk = _chacha20_block(key, counter, nonce)
        counter = (counter + 1) & 0xFFFFFFFF
        chunk = mv[off : off + 64]
        for i in range(len(chunk)):
            out[off + i] = chunk[i] ^ blk[i]
    return bytes(out)


def _poly1305_mac(otk: bytes, msg: bytes) -> bytes:
    r = int.from_bytes(otk[:16], "little")
    r &= 0x0FFFFFFC0FFFFFFC0FFFFFFC0FFFFFFF
    s = int.from_bytes(otk[16:32], "little")
    p = (1 << 130) - 5
    acc = 0
    for off in range(0, len(msg), 16):
        chunk = msg[off : off + 16]
        n = int.from_bytes(chunk + b"\x01", "little")
        acc = ((acc + n) * r) % p
    return ((acc + s) & ((1 << 128) - 1)).to_bytes(16, "little")


def _pad16(data: bytes) -> bytes:
    rem = len(data) % 16
    return b"" if rem == 0 else b"\x00" * (16 - rem)


def aead_seal(key: bytes, nonce: bytes, aad: bytes, plaintext: bytes) -> Tuple[bytes, bytes]:
    otk = _chacha20_block(key, 0, nonce)[:32]
    ct = _chacha20_xor(key, 1, nonce, plaintext)
    mac_data = aad + _pad16(aad) + ct + _pad16(ct) + struct.pack("<QQ", len(aad), len(ct))
    tag = _poly1305_mac(otk, mac_data)
    return ct, tag


def aead_open(key: bytes, nonce: bytes, aad: bytes, ciphertext: bytes, tag: bytes) -> Optional[bytes]:
    otk = _chacha20_block(key, 0, nonce)[:32]
    mac_data = aad + _pad16(aad) + ciphertext + _pad16(ciphertext) + struct.pack("<QQ", len(aad), len(ciphertext))
    expected = _poly1305_mac(otk, mac_data)
    if expected != tag:
        return None
    return _chacha20_xor(key, 1, nonce, ciphertext)


def self_test_rfc8439() -> None:
    key = bytes(range(0x80, 0xA0))
    nonce = bytes([0x07, 0x00, 0x00, 0x00, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47])
    aad = bytes([0x50, 0x51, 0x52, 0x53, 0xC0, 0xC1, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7])
    pt = b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it."
    exp_ct = bytes.fromhex(
        "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
        "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
        "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
        "3ff4def08e4b7a9de576d26586cec64b6116"
    )
    exp_tag = bytes.fromhex("1ae10b594f09e26a7e902ecbd0600691")
    ct, tag = aead_seal(key, nonce, aad, pt)
    assert ct == exp_ct and tag == exp_tag, "RFC 8439 seal test vector failed"
    assert aead_open(key, nonce, aad, ct, tag) == pt, "RFC 8439 open test vector failed"


def derive_data_pack_key() -> bytes:
    """Exact mirror of CryptoAEAD::DeriveDataPackKey() in src/core/CryptoAEAD.cpp."""
    shard_a = [
        0x4A, 0x91, 0x2F, 0xE3, 0x67, 0x18, 0xC4, 0x5B,
        0x8E, 0x33, 0xA9, 0x0D, 0xF2, 0x74, 0x1B, 0x6C,
        0xD5, 0x42, 0x9E, 0x07, 0x83, 0xBA, 0x26, 0x51,
        0xEC, 0x19, 0x70, 0xAF, 0x38, 0xC1, 0x54, 0x9B,
    ]
    shard_b = [
        0x21, 0xD4, 0x7A, 0x19, 0xB3, 0x6E, 0x05, 0x8C,
        0x47, 0xF1, 0x22, 0x9A, 0x3D, 0x88, 0xC6, 0x13,
        0x59, 0xE0, 0x4B, 0x72, 0x1F, 0xA4, 0x69, 0x30,
        0x85, 0xDE, 0x03, 0x4E, 0x97, 0x2C, 0xF8, 0x61,
    ]
    out = bytearray(32)
    for i in range(32):
        mixed = shard_a[i] ^ shard_b[(i * 7 + 3) & 31]
        out[i] = (((mixed << 3) | (mixed >> 5)) & 0xFF) ^ ((i * 0x5B + 0xA5) & 0xFF)
    return bytes(out)


# ======================================================================
# 2. Pure-Python MessagePack Encoder (compatible with nlohmann::json::from_msgpack)
# ======================================================================

def _pack_msgpack_into(obj: Any, buf: bytearray) -> None:
    if obj is None:
        buf.append(0xC0)
    elif isinstance(obj, bool):
        buf.append(0xC3 if obj else 0xC2)
    elif isinstance(obj, int):
        if 0 <= obj <= 0x7F:
            buf.append(obj)
        elif -32 <= obj < 0:
            buf.append(obj & 0xFF)
        elif 0 <= obj <= 0xFF:
            buf.extend((0xCC, obj))
        elif 0 <= obj <= 0xFFFF:
            buf.extend(struct.pack(">BH", 0xCD, obj))
        elif 0 <= obj <= 0xFFFFFFFF:
            buf.extend(struct.pack(">BI", 0xCE, obj))
        elif 0 <= obj <= 0xFFFFFFFFFFFFFFFF:
            buf.extend(struct.pack(">BQ", 0xCF, obj))
        elif -128 <= obj < 0:
            buf.extend(struct.pack(">Bb", 0xD0, obj))
        elif -32768 <= obj < 0:
            buf.extend(struct.pack(">Bh", 0xD1, obj))
        elif -2147483648 <= obj < 0:
            buf.extend(struct.pack(">Bi", 0xD2, obj))
        else:
            buf.extend(struct.pack(">Bq", 0xD3, obj))
    elif isinstance(obj, float):
        buf.extend(struct.pack(">Bd", 0xCB, obj))
    elif isinstance(obj, str):
        raw = obj.encode("utf-8")
        n = len(raw)
        if n <= 31:
            buf.append(0xA0 | n)
        elif n <= 0xFF:
            buf.extend((0xD9, n))
        elif n <= 0xFFFF:
            buf.extend(struct.pack(">BH", 0xDA, n))
        else:
            buf.extend(struct.pack(">BI", 0xDB, n))
        buf.extend(raw)
    elif isinstance(obj, (list, tuple)):
        n = len(obj)
        if n <= 15:
            buf.append(0x90 | n)
        elif n <= 0xFFFF:
            buf.extend(struct.pack(">BH", 0xDC, n))
        else:
            buf.extend(struct.pack(">BI", 0xDD, n))
        for item in obj:
            _pack_msgpack_into(item, buf)
    elif isinstance(obj, dict):
        n = len(obj)
        if n <= 15:
            buf.append(0x80 | n)
        elif n <= 0xFFFF:
            buf.extend(struct.pack(">BH", 0xDE, n))
        else:
            buf.extend(struct.pack(">BI", 0xDF, n))
        for k, v in obj.items():
            _pack_msgpack_into(str(k), buf)
            _pack_msgpack_into(v, buf)
    else:
        raise TypeError(f"Unsupported type for MessagePack JSON encoding: {type(obj)}")


def encode_msgpack(obj: Any) -> bytes:
    buf = bytearray()
    _pack_msgpack_into(obj, buf)
    return bytes(buf)


# ======================================================================
# 3. Raw DEFLATE (matches raylib sdeflate/sinflate) & Bit-Exact Lossless PNG Optimizer
# ======================================================================

def compress_raw_deflate(raw: bytes) -> bytes:
    if not raw:
        return b""
    comp = zlib.compressobj(level=9, wbits=-zlib.MAX_WBITS)
    return comp.compress(raw) + comp.flush()


def decompress_raw_deflate(comp: bytes) -> bytes:
    if not comp:
        return b""
    return zlib.decompress(comp, wbits=-zlib.MAX_WBITS)


def hash_path_fnv1a(norm_path: str) -> int:
    h = 14695981039346656037
    for b in norm_path.encode("utf-8"):
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def optimize_png_lossless(raw_bytes: bytes) -> bytes:
    """Bit-exact lossless PNG optimization.
    Tries:
      1. Re-encoding RGBA with optimize=True, compress_level=9.
      2. If <=256 unique RGBA colors, exact indexed palette PNG + tRNS alpha table.
    Every candidate is decoded back to RGBA and verified byte-for-byte identical to the original!
    """
    best = raw_bytes
    try:
        orig_img = Image.open(io.BytesIO(raw_bytes)).convert("RGBA")
        orig_rgba = orig_img.tobytes()
        w, h = orig_img.size

        # Candidate 1: Optimized RGBA PNG
        bio_rgba = io.BytesIO()
        orig_img.save(bio_rgba, format="PNG", optimize=True, compress_level=9)
        cand_rgba = bio_rgba.getvalue()
        if len(cand_rgba) < len(best):
            chk = Image.open(io.BytesIO(cand_rgba)).convert("RGBA").tobytes()
            if chk == orig_rgba:
                best = cand_rgba

        # Candidate 2: Exact lossless Indexed Palette PNG (when <= 256 unique RGBA tuples)
        colors = orig_img.getcolors(maxcolors=256)
        if colors is not None and len(colors) <= 256:
            # Sort by alpha ascending so transparent pixels pack at the front (smaller tRNS chunk!)
            palette_rgba = sorted([rgba for _, rgba in colors], key=lambda c: (c[3], c[0], c[1], c[2]))
            color_to_idx = {rgba: idx for idx, rgba in enumerate(palette_rgba)}

            pixels = orig_img.get_flattened_data() if hasattr(orig_img, "get_flattened_data") else orig_img.getdata()
            idx_bytes = bytes(color_to_idx[px] for px in pixels)
            p_img = Image.frombytes("P", (w, h), idx_bytes)

            pal_rgb = bytearray(256 * 3)
            trns = bytearray()
            last_non_opaque = -1
            for idx, (r, g, b, a) in enumerate(palette_rgba):
                pal_rgb[idx * 3 + 0] = r
                pal_rgb[idx * 3 + 1] = g
                pal_rgb[idx * 3 + 2] = b
                if a < 255:
                    last_non_opaque = idx
            p_img.putpalette(bytes(pal_rgb))

            bio_p = io.BytesIO()
            if last_non_opaque >= 0:
                trns = bytes(palette_rgba[i][3] for i in range(last_non_opaque + 1))
                p_img.save(bio_p, format="PNG", optimize=True, compress_level=9, transparency=trns)
            else:
                p_img.save(bio_p, format="PNG", optimize=True, compress_level=9)

            cand_p = bio_p.getvalue()
            if len(cand_p) < len(best):
                chk_p = Image.open(io.BytesIO(cand_p)).convert("RGBA").tobytes()
                if chk_p == orig_rgba:
                    best = cand_p
    except Exception:
        return raw_bytes
    return best


# ======================================================================
# 4. JBPK v1 Archive Writer & Self-Verifier
# ======================================================================

def write_jbpk(out_path: Path, entries: List[Dict[str, Any]], archive_flags: int) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    header_placeholder = b"\x00" * 24
    index_records: List[bytes] = []

    with open(out_path, "wb") as f:
        f.write(header_placeholder)
        for e in entries:
            data_offset = f.tell()
            stored: bytes = e["stored"]
            f.write(stored)

            norm_path: str = e["norm_path"]
            path_bytes = norm_path.encode("utf-8")
            rec = struct.pack(
                "<QQIIIH12s16s",
                hash_path_fnv1a(norm_path),
                data_offset,
                len(stored),
                e["raw_size"],
                e["flags"],
                len(path_bytes),
                e["nonce"],
                e["tag"],
            ) + path_bytes
            index_records.append(rec)

        index_offset = f.tell()
        for rec in index_records:
            f.write(rec)

        f.seek(0)
        hdr = struct.pack("<4sIIIQ", b"JBPK", 1, archive_flags, len(entries), index_offset)
        f.write(hdr)


def verify_jbpk(pak_path: Path, key: Optional[bytes]) -> int:
    blob = pak_path.read_bytes()
    magic, version, _flags, count, idx_off = struct.unpack_from("<4sIIIQ", blob, 0)
    assert magic == b"JBPK" and version == 1, f"Bad header in {pak_path}"
    pos = idx_off
    for _ in range(count):
        phash, doff, ssz, rsz, eflags, plen, nonce, tag = struct.unpack_from("<QQIIIH12s16s", blob, pos)
        pos += 58
        path_bytes = blob[pos : pos + plen]
        pos += plen
        norm_path = path_bytes.decode("utf-8")
        assert hash_path_fnv1a(norm_path) == phash, f"Hash mismatch for {norm_path}"
        payload = blob[doff : doff + ssz]
        if eflags & FLAG_ENCRYPTED:
            assert key is not None
            opened = aead_open(key, nonce, path_bytes, payload, tag)
            assert opened is not None, f"AEAD tag failed for {norm_path}"
            payload = opened
        if eflags & FLAG_COMPRESSED:
            payload = decompress_raw_deflate(payload)
            assert len(payload) == rsz, f"Raw size mismatch for {norm_path}"
    return count


def build_data_pack(root: Path, out_pak: Path, key: bytes, edition: str = "release") -> Dict[str, Any]:
    data_dir = root / "data"
    entries: List[Dict[str, Any]] = []
    total_orig = 0
    total_stored = 0
    msgpack_count = 0
    stripped_string_keys = 0
    norm_edition = (edition or "release").strip().lower()

    for p in sorted(data_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        # Exclude designer-only art/audio request prompt queues from shipping data.pak
        if rel in ("data/art_requests.json", "data/audio_requests.json"):
            continue
        orig_bytes = p.read_bytes()
        total_orig += len(orig_bytes)

        eflags = FLAG_COMPRESSED | FLAG_ENCRYPTED
        if p.suffix.lower() == ".json":
            parsed = json.loads(orig_bytes.decode("utf-8"))
            if rel == "data/strings.json" and isinstance(parsed, dict) and isinstance(parsed.get("strings"), dict):
                raw_strings: Dict[str, Any] = parsed["strings"]
                filtered_strings: Dict[str, Any] = {}
                for sk, sv in raw_strings.items():
                    if sk.startswith("dev.") or sk.startswith("rl.debug_"):
                        stripped_string_keys += 1
                        continue
                    if norm_edition == "release" and sk.startswith("demo."):
                        stripped_string_keys += 1
                        continue
                    filtered_strings[sk] = sv
                parsed["strings"] = filtered_strings
            raw_payload = encode_msgpack(parsed)
            eflags |= FLAG_MSGPACK
            msgpack_count += 1
        else:
            raw_payload = orig_bytes

        comp = compress_raw_deflate(raw_payload)
        nonce = os.urandom(12)
        aad = rel.encode("utf-8")
        ct, tag = aead_seal(key, nonce, aad, comp)

        total_stored += len(ct)
        entries.append({
            "norm_path": rel,
            "stored": ct,
            "raw_size": len(raw_payload),
            "flags": eflags,
            "nonce": nonce,
            "tag": tag,
        })

    write_jbpk(out_pak, entries, archive_flags=FLAG_COMPRESSED | FLAG_ENCRYPTED)
    verified = verify_jbpk(out_pak, key)
    return {
        "pack": str(out_pak),
        "edition": norm_edition,
        "entries": verified,
        "msgpack_json_count": msgpack_count,
        "stripped_string_keys": stripped_string_keys,
        "raw_bytes": total_orig,
        "pack_bytes": out_pak.stat().st_size,
        "reduction_pct": round((1.0 - out_pak.stat().st_size / max(1, total_orig)) * 100.0, 1),
    }


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def collect_base_snapshot(root: Path, client_version: str, data_schema_version: int) -> Dict[str, Any]:
    assets_hashes: Dict[str, str] = {}
    data_hashes: Dict[str, str] = {}
    for p in sorted((root / "assets").rglob("*")):
        if p.is_file():
            rel = p.relative_to(root).as_posix()
            assets_hashes[rel] = sha256_file(p)
    for p in sorted((root / "data").rglob("*")):
        if p.is_file():
            rel = p.relative_to(root).as_posix()
            if rel == "data/art_requests.json":
                continue
            data_hashes[rel] = sha256_file(p)
    return {
        "client_version": client_version,
        "data_schema_version": data_schema_version,
        "assets": assets_hashes,
        "data": data_hashes,
    }


def build_assets_pack(root: Path, out_pak: Path, only_rel_paths: Optional[List[str]] = None) -> Dict[str, Any]:
    assets_dir = root / "assets"
    only_set = set(only_rel_paths) if only_rel_paths is not None else None
    entries: List[Dict[str, Any]] = []
    total_orig = 0
    total_png_orig = 0
    total_png_opt = 0
    png_count = 0

    for p in sorted(assets_dir.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        if only_set is not None and rel not in only_set:
            continue
        orig_bytes = p.read_bytes()
        total_orig += len(orig_bytes)

        stored = orig_bytes
        if p.suffix.lower() == ".png":
            png_count += 1
            total_png_orig += len(orig_bytes)
            stored = optimize_png_lossless(orig_bytes)
            total_png_opt += len(stored)

        entries.append({
            "norm_path": rel,
            "stored": stored,
            "raw_size": len(stored),
            "flags": 0,
            "nonce": b"\x00" * 12,
            "tag": b"\x00" * 16,
        })

    write_jbpk(out_pak, entries, archive_flags=0)
    verified = verify_jbpk(out_pak, None)
    return {
        "pack": str(out_pak),
        "entries": verified,
        "png_count": png_count,
        "png_raw_bytes": total_png_orig,
        "png_opt_bytes": total_png_opt,
        "png_reduction_pct": round((1.0 - total_png_opt / max(1, total_png_orig)) * 100.0, 1) if png_count else 0.0,
        "raw_bytes": total_orig,
        "pack_bytes": out_pak.stat().st_size,
        "sha256": sha256_file(out_pak),
        "reduction_pct": round((1.0 - out_pak.stat().st_size / max(1, total_orig)) * 100.0, 1) if total_orig else 0.0,
    }


def build_patch_release(root: Path, args: argparse.Namespace, key: bytes) -> Dict[str, Any]:
    patch_out = Path(args.patch_out)
    if not patch_out.is_absolute():
        patch_out = (root / patch_out).resolve()
    patch_out.mkdir(parents=True, exist_ok=True)

    base_url = (args.base_url or "").rstrip("/")
    min_ver = args.min_client_version or args.client_version
    latest_ver = args.latest_client_version or args.client_version

    manifest: Dict[str, Any] = {
        "manifest_version": 1,
        "min_client_version": min_ver,
        "latest_client_version": latest_ver,
        "force_client_update": bool(args.force_client_update),
        "client_download_url": args.download_url or "",
        "update_notice": {
            "title": args.notice_title or "",
            "message": args.notice_message or "",
        },
        "data_schema_version": int(args.data_schema_version),
    }

    data_patch_info: Optional[Dict[str, Any]] = None
    assets_patch_info: Optional[Dict[str, Any]] = None

    if args.data_patch_version:
        dver = args.data_patch_version.strip()
        rel_url_path = f"patches/{dver}/data_patch.pak"
        pak_dst = patch_out / rel_url_path
        data_res = build_data_pack(root, pak_dst, key, edition=args.edition)
        data_sha = sha256_file(pak_dst)
        data_res["sha256"] = data_sha
        manifest["data_patch"] = {
            "version": dver,
            "url": f"{base_url}/{rel_url_path}" if base_url else rel_url_path,
            "sha256": data_sha,
            "size": data_res["pack_bytes"],
            "notes": args.data_notes or "",
        }
        data_patch_info = data_res

    if args.assets_patch_version:
        aver = args.assets_patch_version.strip()
        changed_assets: List[str] = []
        if args.include_assets:
            for item in args.include_assets:
                norm = item.replace("\\", "/").lstrip("/")
                if (root / norm).is_file():
                    changed_assets.append(norm)
        elif args.base_snapshot:
            snap_path = Path(args.base_snapshot)
            if not snap_path.is_absolute():
                snap_path = (root / snap_path).resolve()
            snap = json.loads(snap_path.read_text(encoding="utf-8"))
            base_map: Dict[str, str] = snap.get("assets", {})
            for p in sorted((root / "assets").rglob("*")):
                if not p.is_file():
                    continue
                rel = p.relative_to(root).as_posix()
                if base_map.get(rel) != sha256_file(p):
                    changed_assets.append(rel)
        else:
            # No snapshot provided -> pack all assets
            changed_assets = [
                p.relative_to(root).as_posix()
                for p in sorted((root / "assets").rglob("*"))
                if p.is_file()
            ]

        if changed_assets:
            rel_url_path = f"patches/{aver}/assets_patch.pak"
            pak_dst = patch_out / rel_url_path
            assets_res = build_assets_pack(root, pak_dst, only_rel_paths=changed_assets)
            manifest["assets_patch"] = {
                "version": aver,
                "url": f"{base_url}/{rel_url_path}" if base_url else rel_url_path,
                "sha256": assets_res["sha256"],
                "size": assets_res["pack_bytes"],
                "notes": args.assets_notes or "",
            }
            assets_patch_info = assets_res
            assets_patch_info["changed_files"] = changed_assets
        else:
            manifest["assets_patch"] = {
                "version": "",
                "url": "",
                "sha256": "",
                "size": 0,
                "notes": "No asset changes detected against base snapshot",
            }

    manifest_path = patch_out / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return {
        "ok": True,
        "mode": "patch",
        "patch_out": str(patch_out),
        "manifest_path": str(manifest_path),
        "manifest": manifest,
        "data_patch": data_patch_info,
        "assets_patch": assets_patch_info,
    }


def main(argv: Optional[List[str]] = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        try:
            sys.stdout.reconfigure(encoding="utf-8")
        except Exception:
            pass

    self_test_rfc8439()

    ap = argparse.ArgumentParser(description="Package shipping assets.pak/data.pak and Read-Only hot-patch manifests (JBPK v1)")
    ap.add_argument("--root", default=None, help="Project root directory")
    ap.add_argument("--edition", choices=["demo", "release"], default="release", help="Shipping edition: demo (keeps demo.* strings) or release (strips dev.* & demo.*)")
    ap.add_argument("--out-dir", default="dist/JangbaekRPG", dest="out_dir", help="Shipping bundle output directory")
    ap.add_argument("--exe", default=None, help="Optional compiled JangbaekRPG.exe path to copy into shipping bundle")
    ap.add_argument("--client-version", default="0.1.0", dest="client_version", help="Base client semantic version")
    ap.add_argument("--data-schema-version", type=int, default=1, dest="data_schema_version", help="Data schema compatibility version")
    ap.add_argument("--write-snapshot", default=None, dest="write_snapshot", help="Output path for base_snapshot.json (default: <out-dir>/../base_snapshot.json)")

    # Hot-patch & manifest generator options
    ap.add_argument("--patch-out", default=None, dest="patch_out", help="Generate static hot-patch directory + manifest.json instead of full bundle")
    ap.add_argument("--base-snapshot", default=None, dest="base_snapshot", help="Base release base_snapshot.json for delta assets_patch.pak diffing")
    ap.add_argument("--include-assets", nargs="*", default=None, dest="include_assets", help="Explicit relative asset paths for delta assets_patch.pak")
    ap.add_argument("--base-url", default="", dest="base_url", help="Public base URL where --patch-out contents will be hosted")
    ap.add_argument("--min-client-version", default=None, dest="min_client_version", help="Minimum compatible client version in manifest.json")
    ap.add_argument("--latest-client-version", default=None, dest="latest_client_version", help="Latest downloadable client version in manifest.json")
    ap.add_argument("--force-client-update", action="store_true", dest="force_client_update", help="Mark client update as required/blocking")
    ap.add_argument("--download-url", default="", dest="download_url", help="Client download/releases page URL")
    ap.add_argument("--notice-title", default="", dest="notice_title", help="Custom client update notice modal title")
    ap.add_argument("--notice-message", default="", dest="notice_message", help="Custom client update notice modal message")
    ap.add_argument("--data-patch-version", default="", dest="data_patch_version", help="Version tag for data_patch.pak (e.g. 0.1.0-d2)")
    ap.add_argument("--assets-patch-version", default="", dest="assets_patch_version", help="Version tag for delta assets_patch.pak (e.g. 0.1.0-a1)")
    ap.add_argument("--data-notes", default="", dest="data_notes", help="Short changelog notes for data_patch")
    ap.add_argument("--assets-notes", default="", dest="assets_notes", help="Short changelog notes for assets_patch")
    ap.add_argument("--json", action="store_true", dest="as_json")
    args = ap.parse_args(argv)

    root = Path(args.root).resolve() if args.root else Path(__file__).resolve().parent.parent
    key = derive_data_pack_key()

    if args.patch_out:
        summary = build_patch_release(root, args, key)
        if args.as_json:
            print(json.dumps(summary, ensure_ascii=False, indent=2))
        else:
            print(f"[PackPatch] Output: {summary['patch_out']}")
            print(f"  manifest.json : {summary['manifest_path']}")
            if summary["data_patch"]:
                dp = summary["data_patch"]
                print(f"  data_patch    : {dp['entries']} files | {dp['pack_bytes']/1024:.1f} KB | sha256={dp['sha256'][:16]}...")
            if summary["assets_patch"]:
                ap_info = summary["assets_patch"]
                print(f"  assets_patch  : {ap_info['entries']} delta files | {ap_info['pack_bytes']/1024:.1f} KB | sha256={ap_info['sha256'][:16]}...")
        return 0

    out_dir = Path(args.out_dir)
    if not out_dir.is_absolute():
        out_dir = (root / out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    data_res = build_data_pack(root, out_dir / "data.pak", key, edition=args.edition)
    data_res["sha256"] = sha256_file(out_dir / "data.pak")
    assets_res = build_assets_pack(root, out_dir / "assets.pak")

    snapshot_path = Path(args.write_snapshot) if args.write_snapshot else (out_dir.parent / "base_snapshot.json")
    if not snapshot_path.is_absolute():
        snapshot_path = (root / snapshot_path).resolve()
    snapshot = collect_base_snapshot(root, args.client_version, args.data_schema_version)
    snapshot_path.parent.mkdir(parents=True, exist_ok=True)
    snapshot_path.write_text(json.dumps(snapshot, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    copied_exe = ""
    if args.exe:
        exe_src = Path(args.exe)
        if not exe_src.is_absolute():
            exe_src = (root / exe_src).resolve()
        if not exe_src.exists():
            raise FileNotFoundError(f"Executable not found: {exe_src}")
        exe_dst = out_dir / exe_src.name
        shutil.copy2(exe_src, exe_dst)
        copied_exe = str(exe_dst)

    summary = {
        "ok": True,
        "out_dir": str(out_dir),
        "exe": copied_exe,
        "base_snapshot": str(snapshot_path),
        "data_pak": data_res,
        "assets_pak": assets_res,
    }
    if args.as_json:
        print(json.dumps(summary, ensure_ascii=False, indent=2))
    else:
        print(f"[PackRelease] Edition: {args.edition.upper()} | Output: {out_dir}")
        print(
            f"  data.pak      : {data_res['entries']} files ({data_res['msgpack_json_count']} MessagePack JSON, "
            f"stripped {data_res['stripped_string_keys']} non-{args.edition} strings) | "
            f"{data_res['raw_bytes']/1024:.1f} KB -> {data_res['pack_bytes']/1024:.1f} KB (-{data_res['reduction_pct']}%, ChaCha20-Poly1305 AEAD)"
        )
        print(
            f"  assets.pak    : {assets_res['entries']} files ({assets_res['png_count']} PNG lossless opt: "
            f"{assets_res['png_raw_bytes']/1024:.1f} KB -> {assets_res['png_opt_bytes']/1024:.1f} KB, -{assets_res['png_reduction_pct']}%) | "
            f"Total {assets_res['raw_bytes']/(1024*1024):.2f} MB -> {assets_res['pack_bytes']/(1024*1024):.2f} MB (-{assets_res['reduction_pct']}%)"
        )
        print(f"  base_snapshot : {snapshot_path}")
        if copied_exe:
            print(f"  executable    : {copied_exe}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
