#!/usr/bin/env python3
"""Deterministic SSE NIF builder for Firebird's animated hawk mesh.

Extracts the BirdOPreyBody01 subtree (body + 2-joint left/right wings, 5 rigid BSTriShape
parts, vanilla FXbird01 textures) from Skyrim - Meshes0.bsa's meshes\\critters\\fchawk\\fchawknonest.nif,
strips the sky-circling NiPathInterpolator, EditorMarker, and NiTransformControllers, centers
and scales the hawk to projectile scale (0.55), and writes a clean SSE NIF (user=12, user2=100):
    content/meshes/Firebird/FirebirdHawk.nif
"""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BSA = Path(r"D:\Games\stb\Data\Skyrim - Meshes0.bsa")
DEFAULT_OUT = ROOT / "content" / "meshes" / "Firebird" / "FirebirdHawk.nif"
SOURCE_NIF_PATH = "meshes\\critters\\fchawk\\fchawknonest.nif"
HAWK_SCALE = 0.55

REQUIRED_NODES = (
    "FirebirdHawk",
    "BirdOPreyBody01",
    "bopWingR05",
    "bopWingR06",
    "bopWingL05",
    "bopWingL06",
)

# Original block indices kept from fchawknonest.nif (order defines new block indices 0..22).
KEPT_OLD_INDICES = (
    0,   # BSFadeNode (root)
    1,   # BSXFlags
    14,  # NiNode BirdOPreyBody01
    15,  # NiNode bopWingR05
    19,  # NiNode bopWingR06
    23,  # BSTriShape bopWingR06:0
    24,  # BSLightingShaderProperty
    25,  # BSShaderTextureSet (shared by all 5 shapes)
    26,  # NiAlphaProperty
    27,  # BSTriShape bopWingR05:0
    28,  # BSLightingShaderProperty
    29,  # NiAlphaProperty
    30,  # NiNode bopWingL05
    34,  # NiNode bopWingL06
    38,  # BSTriShape bopWingL06:0
    39,  # BSLightingShaderProperty
    40,  # NiAlphaProperty
    41,  # BSTriShape bopWingL05:0
    42,  # BSLightingShaderProperty
    43,  # NiAlphaProperty
    44,  # BSTriShape BirdOPreyBody01:0
    45,  # BSLightingShaderProperty
    46,  # NiAlphaProperty
)


def lz4_decompress_block(src: bytes) -> bytearray:
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        tok = src[i]
        i += 1
        lit = tok >> 4
        if lit == 15:
            while True:
                b = src[i]
                i += 1
                lit += b
                if b != 255:
                    break
        out.extend(src[i : i + lit])
        i += lit
        if i >= n:
            break
        off = src[i] | (src[i + 1] << 8)
        i += 2
        ml = (tok & 0xF) + 4
        if (tok & 0xF) == 15:
            while True:
                b = src[i]
                i += 1
                ml += b
                if b != 255:
                    break
        start = len(out) - off
        for k in range(ml):
            out.append(out[start + k])
    return out


def lz4_frame_decompress(data: bytes) -> bytes:
    if data[:4] != b"\x04\x22\x4D\x18":
        raise ValueError(f"Unexpected LZ4 frame magic: {data[:4].hex()}")
    flg = data[4]
    p = 6
    if flg & 0x08:
        p += 8
    if flg & 0x01:
        p += 4
    p += 1  # header checksum
    out = bytearray()
    while p + 4 <= len(data):
        (bsz,) = struct.unpack_from("<I", data, p)
        p += 4
        if bsz == 0:
            break
        uncomp = bool(bsz & 0x80000000)
        bsz &= 0x7FFFFFFF
        blk = data[p : p + bsz]
        p += bsz
        if flg & 0x10:
            p += 4
        out.extend(blk if uncomp else lz4_decompress_block(blk))
    return bytes(out)


def read_file_from_bsa(bsa_path: Path, target_lower: str) -> bytes:
    with bsa_path.open("rb") as f:
        magic, ver, _off, flags, folder_cnt, _fc, _tfl, total_file_len, _ff = struct.unpack("<4sIIIIIIII", f.read(36))
        if magic != b"BSA\x00" or ver != 105:
            raise ValueError(f"Unsupported BSA format in {bsa_path}: magic={magic!r} ver={ver}")
        default_comp = bool(flags & 0x4)
        embed_names = bool(flags & 0x100)
        folders = [struct.unpack("<QIIQ", f.read(24))[1] for _ in range(folder_cnt)]
        folder_files = []
        for cnt in folders:
            nlen = f.read(1)[0]
            fname = f.read(nlen).rstrip(b"\x00").decode("latin1")
            recs = [struct.unpack("<QII", f.read(16)) for _ in range(cnt)]
            folder_files.append((fname, recs))
        names_blob = f.read(total_file_len).split(b"\x00")
        idx = 0
        for fname, recs in folder_files:
            for _h, size, foff in recs:
                nm = names_blob[idx].decode("latin1")
                idx += 1
                if f"{fname}\\{nm}".lower() == target_lower:
                    f.seek(foff)
                    blob = f.read(size & 0x3FFFFFFF)
                    if embed_names:
                        blob = blob[1 + blob[0] :]
                    if default_comp ^ bool(size & 0x40000000):
                        return lz4_frame_decompress(blob[4:])
                    return blob
    raise FileNotFoundError(f"Entry '{target_lower}' not found in {bsa_path}")


def parse_nif(blob: bytes) -> dict:
    nl = blob.index(b"\n")
    header_str = blob[:nl].decode("latin1")
    o = nl + 1
    ver, endian, user_ver, num_blocks, user_ver2 = struct.unpack_from("<IBIII", blob, o)
    o += 17
    meta = []
    for _ in range(3):
        ln = blob[o]
        meta.append(blob[o + 1 : o + 1 + ln].decode("latin1"))
        o += 1 + ln
    (num_types,) = struct.unpack_from("<H", blob, o)
    o += 2
    types = []
    for _ in range(num_types):
        (ln,) = struct.unpack_from("<I", blob, o)
        o += 4
        types.append(blob[o : o + ln].decode("latin1"))
        o += ln
    block_type_idx = list(struct.unpack_from(f"<{num_blocks}H", blob, o))
    o += 2 * num_blocks
    block_sizes = list(struct.unpack_from(f"<{num_blocks}I", blob, o))
    o += 4 * num_blocks
    num_strings, _max_str = struct.unpack_from("<II", blob, o)
    o += 8
    strings = []
    for _ in range(num_strings):
        (ln,) = struct.unpack_from("<I", blob, o)
        o += 4
        strings.append(blob[o : o + ln].decode("latin1"))
        o += ln
    (num_groups,) = struct.unpack_from("<I", blob, o)
    o += 4 + 4 * num_groups

    blocks: list[tuple[str, bytes]] = []
    cur = o
    for i in range(num_blocks):
        blocks.append((types[block_type_idx[i]], blob[cur : cur + block_sizes[i]]))
        cur += block_sizes[i]
    footer = blob[cur:]
    return {
        "header_str": header_str,
        "ver": ver,
        "endian": endian,
        "user_ver": user_ver,
        "user_ver2": user_ver2,
        "meta": meta,
        "strings": strings,
        "blocks": blocks,
        "footer": footer,
    }


def pack_node_block(
    name_idx: int,
    extras: list[int],
    flags: int,
    pos: tuple[float, float, float],
    rot: tuple[float, ...],
    scale: float,
    children: list[int],
) -> bytes:
    buf = bytearray()
    buf += struct.pack("<iI", name_idx, len(extras))
    for ex in extras:
        buf += struct.pack("<i", ex)
    buf += struct.pack("<iI", -1, flags)  # controller = -1
    buf += struct.pack("<3f", *pos)
    buf += struct.pack("<9f", *rot)
    buf += struct.pack("<f", scale)
    buf += struct.pack("<iI", -1, len(children))  # collision = -1
    for ch in children:
        buf += struct.pack("<i", ch)
    buf += struct.pack("<I", 0)  # numEffects = 0
    return bytes(buf)


def build_hawk_nif(bsa_path: Path = DEFAULT_BSA) -> bytes:
    src_blob = read_file_from_bsa(bsa_path, SOURCE_NIF_PATH)
    nif = parse_nif(src_blob)
    if nif["user_ver"] != 12 or nif["user_ver2"] != 100:
        raise ValueError(f"Expected SSE NIF user=12 user2=100, got {nif['user_ver']}/{nif['user_ver2']}")

    src_blocks = nif["blocks"]
    src_strings = nif["strings"]
    old_to_new = {old_idx: new_idx for new_idx, old_idx in enumerate(KEPT_OLD_INDICES)}

    new_strings: list[str] = []
    str_to_idx: dict[str, int] = {}

    def intern(text: str) -> int:
        if text not in str_to_idx:
            str_to_idx[text] = len(new_strings)
            new_strings.append(text)
        return str_to_idx[text]

    def remap_str(old_str_idx: int, override: str | None = None) -> int:
        if override is not None:
            return intern(override)
        if old_str_idx < 0:
            return -1
        return intern(src_strings[old_str_idx])

    identity_rot = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)
    new_blocks: list[tuple[str, bytes]] = []

    for old_idx in KEPT_OLD_INDICES:
        btype, bdata = src_blocks[old_idx]
        if old_idx == 0:
            assert btype == "BSFadeNode"
            new_data = pack_node_block(
                name_idx=intern("FirebirdHawk"),
                extras=[old_to_new[1]],
                flags=0x000E,
                pos=(0.0, 0.0, 0.0),
                rot=identity_rot,
                scale=1.0,
                children=[old_to_new[14]],
            )
            new_blocks.append((btype, new_data))
        elif old_idx == 1:
            assert btype == "BSXFlags"
            old_nidx, _old_val = struct.unpack_from("<iI", bdata, 0)
            # Flag 0x0002 = Animated (no Havok collision, no EditorMarker).
            new_blocks.append((btype, struct.pack("<iI", remap_str(old_nidx), 0x00000002)))
        elif btype == "NiNode":
            old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            bo = 8 + 4 * ne
            _ctrl, flg = struct.unpack_from("<iI", bdata, bo)
            bo += 8
            pos = struct.unpack_from("<3f", bdata, bo)
            bo += 12 + 36 + 4  # skip rot, scale
            _coll, nc = struct.unpack_from("<iI", bdata, bo)
            bo += 8
            old_children = struct.unpack_from(f"<{nc}i", bdata, bo)
            new_children = [old_to_new[c] for c in old_children if c in old_to_new]
            node_scale = HAWK_SCALE if old_idx == 14 else 1.0
            new_data = pack_node_block(
                name_idx=remap_str(old_nidx),
                extras=[],
                flags=flg,
                pos=pos,
                rot=identity_rot,
                scale=node_scale,
                children=new_children,
            )
            new_blocks.append((btype, new_data))
        elif btype == "BSTriShape":
            out = bytearray(bdata)
            old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            assert ne == 0
            struct.pack_into("<i", out, 0, remap_str(old_nidx))
            # After name(4) + numExtra(4) + ctrl(4) + flags(4) + pos(12) + rot(36) + scale(4) + coll(4) + bound(16) = 88
            bo = 88
            skin, shader, alpha = struct.unpack_from("<iii", bdata, bo)
            assert skin == -1
            new_shader = old_to_new[shader] if shader >= 0 else -1
            new_alpha = old_to_new[alpha] if alpha >= 0 else -1
            struct.pack_into("<iii", out, bo, -1, new_shader, new_alpha)
            new_blocks.append((btype, bytes(out)))
        elif btype == "BSLightingShaderProperty":
            out = bytearray(bdata)
            _st, old_nidx, ne = struct.unpack_from("<IiI", bdata, 0)
            assert ne == 0
            struct.pack_into("<i", out, 4, remap_str(old_nidx))
            # offset: shaderType(4) + name(4) + numExtra(4) + ctrl(4) + flags1(4) + flags2(4) + uvOff(8) + uvScale(8) = 40
            (old_texset,) = struct.unpack_from("<i", bdata, 40)
            struct.pack_into("<i", out, 40, old_to_new[old_texset] if old_texset >= 0 else -1)
            new_blocks.append((btype, bytes(out)))
        elif btype == "NiAlphaProperty":
            out = bytearray(bdata)
            old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            assert ne == 0
            struct.pack_into("<i", out, 0, remap_str(old_nidx))
            new_blocks.append((btype, bytes(out)))
        elif btype == "BSShaderTextureSet":
            new_blocks.append((btype, bdata))
        else:
            raise ValueError(f"Unexpected block type {btype} at old index {old_idx}")

    # Collect unique block types in deterministic order of first appearance.
    type_list: list[str] = []
    type_to_idx: dict[str, int] = {}
    block_type_indices: list[int] = []
    for btype, _ in new_blocks:
        if btype not in type_to_idx:
            type_to_idx[btype] = len(type_list)
            type_list.append(btype)
        block_type_indices.append(type_to_idx[btype])

    out = bytearray()
    out += (nif["header_str"] + "\n").encode("latin1")
    out += struct.pack("<IBIII", nif["ver"], nif["endian"], 12, len(new_blocks), 100)
    for m in ("Firebird", "BuildHawkNif.py", ""):
        mb = m.encode("latin1")
        out += struct.pack("<B", len(mb)) + mb
    out += struct.pack("<H", len(type_list))
    for t in type_list:
        tb = t.encode("latin1")
        out += struct.pack("<I", len(tb)) + tb
    for ti in block_type_indices:
        out += struct.pack("<H", ti)
    for _, bdata in new_blocks:
        out += struct.pack("<I", len(bdata))
    max_str = max((len(s) for s in new_strings), default=0)
    out += struct.pack("<II", len(new_strings), max_str)
    for s in new_strings:
        sb = s.encode("latin1")
        out += struct.pack("<I", len(sb)) + sb
    out += struct.pack("<I", 0)  # numGroups = 0
    for _, bdata in new_blocks:
        out += bdata
    out += struct.pack("<Ii", 1, 0)  # numRoots = 1, root = 0
    return bytes(out)


def verify_nif_blob(blob: bytes) -> list[str]:
    errors: list[str] = []
    try:
        parsed = parse_nif(blob)
    except Exception as exc:
        return [f"Failed to parse NIF: {exc}"]

    if parsed["user_ver"] != 12 or parsed["user_ver2"] != 100:
        errors.append(f"Expected SSE NIF user=12/user2=100, got {parsed['user_ver']}/{parsed['user_ver2']}")
    types = [t for t, _ in parsed["blocks"]]
    for forbidden in ("NiPathInterpolator", "NiTransformController", "NiTriShape", "bhkCollisionObject"):
        if forbidden in types:
            errors.append(f"Forbidden block type present in FirebirdHawk.nif: {forbidden}")
    if types.count("BSTriShape") != 5:
        errors.append(f"Expected 5 BSTriShape blocks, found {types.count('BSTriShape')}")
    strings = set(parsed["strings"])
    for req in REQUIRED_NODES:
        if req not in strings:
            errors.append(f"Missing required node string '{req}' in FirebirdHawk.nif")
    if "EditorMarker" in strings:
        errors.append("EditorMarker must not be present in FirebirdHawk.nif")
    if parsed["footer"] != struct.pack("<Ii", 1, 0):
        errors.append(f"Unexpected NIF footer: {parsed['footer'].hex()}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Build deterministic FirebirdHawk.nif from vanilla Skyrim BSA.")
    parser.add_argument("--bsa", type=Path, default=DEFAULT_BSA, help="Path to Skyrim - Meshes0.bsa")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUT, help="Output NIF path")
    parser.add_argument("--check", action="store_true", help="Verify FirebirdHawk.nif structure and BSA sync")
    args = parser.parse_args()

    if args.check:
        if not args.output.is_file():
            print(f"[FAIL] Missing {args.output}", file=sys.stderr)
            return 1
        actual = args.output.read_bytes()
        errs = verify_nif_blob(actual)
        if errs:
            for e in errs:
                print(f"[FAIL] {e}", file=sys.stderr)
            return 1
        if args.bsa.is_file():
            expected = build_hawk_nif(args.bsa)
            if actual != expected:
                print(
                    f"[FAIL] {args.output} is out of sync with tools/BuildHawkNif.py "
                    f"({len(actual)} vs {len(expected)} bytes)",
                    file=sys.stderr,
                )
                return 1
        print(f"[OK] {args.output} ({len(actual)} bytes, SSE user2=100, 5 BSTriShape, 4 wing joints)")
        return 0

    blob = build_hawk_nif(args.bsa)
    errs = verify_nif_blob(blob)
    if errs:
        for e in errs:
            print(f"[FAIL] {e}", file=sys.stderr)
        return 1
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(blob)
    print(f"Generated {args.output} ({len(blob)} bytes, SSE user2=100, 5 BSTriShape, 4 wing joints)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
