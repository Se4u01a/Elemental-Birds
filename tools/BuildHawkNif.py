#!/usr/bin/env python3
"""Deterministic SSE NIF builder for Firebird's elemental animated hawk meshes.

Extracts the BirdOPreyBody01 subtree (body + 2-joint left/right wings, 5 rigid BSTriShape
parts, vanilla FXbird01 textures) from Skyrim - Meshes0.bsa's meshes\\critters\\fchawk\\fchawknonest.nif,
strips the sky-circling NiPathInterpolator, EditorMarker, and NiTransformControllers, centers
and scales the hawk to projectile scale (0.55), and writes clean SSE NIFs (user=12, user2=100):
    content/meshes/Firebird/FirebirdHawk.nif
    content/meshes/Firebird/FrostBirdHawk.nif
    content/meshes/Firebird/LightningBirdHawk.nif
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BSA = Path(r"D:\Games\stb\Data\Skyrim - Meshes0.bsa")
MESH_OUT_DIR = ROOT / "content" / "meshes" / "Firebird"
DEFAULT_OUT = MESH_OUT_DIR / "FirebirdHawk.nif"
SOURCE_NIF_PATH = "meshes\\critters\\fchawk\\fchawknonest.nif"
HAWK_SCALE = 0.55

BASE_REQUIRED_NODES = (
    "BirdOPreyBody01",
    "bopWingR05",
    "bopWingR06",
    "bopWingL05",
    "bopWingL06",
)
REQUIRED_NODES = ("FirebirdHawk",) + BASE_REQUIRED_NODES

IDENTITY_ROT = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)
ADDON15_ROT = (1.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0, 0.0)
ADDON18_ROT = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, -1.0, 0.0)
SHADER_FLAG_OWN_EMIT = 1 << 22


@dataclass(frozen=True)
class AddonSpec:
    name: str
    value: int
    pos: tuple[float, float, float]
    rot: tuple[float, ...]


@dataclass(frozen=True)
class HawkVariant:
    key: str
    filename: str
    root_name: str
    bsx_flags: int
    emissive_color: tuple[float, float, float]
    emissive_mult: float
    specular_color: tuple[float, float, float]
    specular_strength: float
    addons: tuple[AddonSpec, ...]


HAWK_VARIANTS: tuple[HawkVariant, ...] = (
    HawkVariant(
        key="fire",
        filename="FirebirdHawk.nif",
        root_name="FirebirdHawk",
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(1.00, 0.50, 0.08),
        emissive_mult=3.80,
        specular_color=(1.00, 0.73, 0.28),
        specular_strength=1.55,
        # FireballProjectile01.nif uses AddOnNode05 for MPSFireBallSparkTrail.
        addons=(AddonSpec("AddOnNode05", 5, (0.0, -18.0, 0.0), IDENTITY_ROT),),
    ),
    HawkVariant(
        key="frost",
        filename="FrostBirdHawk.nif",
        root_name="FrostBirdHawk",
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(0.32, 0.85, 1.00),
        emissive_mult=2.80,
        specular_color=(0.75, 0.96, 1.00),
        specular_strength=1.40,
        # Exact vanilla IceProjectile01.nif frost trail AddOnNodes:
        #   AddOnNode15 -> MPS\MPSFrostMistTrail01.nif
        #   AddOnNode18 -> MPS\MPSFrostMAGIceSpray.nif
        addons=(
            AddonSpec("AddOnNode15", 15, (0.0, -6.0, 0.0), ADDON15_ROT),
            AddonSpec("AddOnNode18", 18, (0.0, -12.0, 0.0), ADDON18_ROT),
        ),
    ),
    HawkVariant(
        key="lightning",
        filename="LightningBirdHawk.nif",
        root_name="LightningBirdHawk",
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(0.48, 0.72, 1.00),
        emissive_mult=3.20,
        specular_color=(0.80, 0.88, 1.00),
        specular_strength=1.60,
        # Verified vanilla shock particle AddOnNodes (Skyrim.esm + ShockWallFX01.nif):
        #   AddOnNode33 -> MPS\MPSShockImpacts01.nif
        #   AddOnNode72 -> MPS\MPSShockImpacts02.nif
        addons=(
            AddonSpec("AddOnNode33", 33, (0.0, -4.0, 0.0), IDENTITY_ROT),
            AddonSpec("AddOnNode72", 72, (0.0, -10.0, 0.0), IDENTITY_ROT),
        ),
    ),
)

VARIANTS_BY_KEY = {v.key: v for v in HAWK_VARIANTS}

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
    total_len = len(blob)
    try:
        nl = blob.index(b"\n")
    except ValueError as exc:
        raise ValueError("NIF header missing newline delimiter") from exc
    header_str = blob[:nl].decode("latin1")
    o = nl + 1
    if o + 17 > total_len:
        raise ValueError("Truncated NIF header")
    ver, endian, user_ver, num_blocks, user_ver2 = struct.unpack_from("<IBIII", blob, o)
    o += 17
    meta = []
    for _ in range(3):
        if o >= total_len:
            raise ValueError("Truncated NIF export metadata")
        ln = blob[o]
        if o + 1 + ln > total_len:
            raise ValueError("Truncated NIF export metadata string")
        meta.append(blob[o + 1 : o + 1 + ln].decode("latin1"))
        o += 1 + ln
    if o + 2 > total_len:
        raise ValueError("Truncated NIF block type count")
    (num_types,) = struct.unpack_from("<H", blob, o)
    o += 2
    types = []
    for _ in range(num_types):
        if o + 4 > total_len:
            raise ValueError("Truncated NIF block type length")
        (ln,) = struct.unpack_from("<I", blob, o)
        o += 4
        if o + ln > total_len:
            raise ValueError("Truncated NIF block type name")
        types.append(blob[o : o + ln].decode("latin1"))
        o += ln
    if o + 2 * num_blocks + 4 * num_blocks + 8 > total_len:
        raise ValueError("Truncated NIF block table or string header")
    block_type_idx = list(struct.unpack_from(f"<{num_blocks}H", blob, o))
    o += 2 * num_blocks
    block_sizes = list(struct.unpack_from(f"<{num_blocks}I", blob, o))
    o += 4 * num_blocks
    num_strings, _max_str = struct.unpack_from("<II", blob, o)
    o += 8
    strings = []
    for _ in range(num_strings):
        if o + 4 > total_len:
            raise ValueError("Truncated NIF string length")
        (ln,) = struct.unpack_from("<I", blob, o)
        o += 4
        if o + ln > total_len:
            raise ValueError("Truncated NIF string entry")
        strings.append(blob[o : o + ln].decode("latin1"))
        o += ln
    if o + 4 > total_len:
        raise ValueError("Truncated NIF groups header")
    (num_groups,) = struct.unpack_from("<I", blob, o)
    if o + 4 + 4 * num_groups > total_len:
        raise ValueError("Truncated NIF groups table")
    o += 4 + 4 * num_groups

    blocks: list[tuple[str, bytes]] = []
    cur = o
    for i in range(num_blocks):
        tidx = block_type_idx[i]
        if tidx >= num_types:
            raise ValueError(f"NIF block {i} type index {tidx} out of range ({num_types})")
        bsz = block_sizes[i]
        if cur + bsz > total_len:
            raise ValueError(f"NIF block {i} ({types[tidx]}) truncated at byte {cur} (need {bsz})")
        blocks.append((types[tidx], blob[cur : cur + bsz]))
        cur += bsz

    footer = blob[cur:]
    if len(footer) < 4:
        raise ValueError(f"Truncated NIF footer: expected at least 4 bytes, got {len(footer)}")
    (num_roots,) = struct.unpack_from("<I", footer, 0)
    expected_footer_len = 4 + 4 * num_roots
    if num_roots < 1:
        raise ValueError("NIF footer must declare at least 1 root block")
    if len(footer) != expected_footer_len:
        raise ValueError(
            f"Malformed NIF footer: expected {expected_footer_len} bytes for {num_roots} root(s), got {len(footer)}"
        )
    roots = list(struct.unpack_from(f"<{num_roots}i", footer, 4))
    for root_idx in roots:
        if not (0 <= root_idx < num_blocks):
            raise ValueError(f"NIF footer root index {root_idx} out of range (0..{num_blocks - 1})")

    return {
        "header_str": header_str,
        "ver": ver,
        "endian": endian,
        "user_ver": user_ver,
        "user_ver2": user_ver2,
        "meta": meta,
        "strings": strings,
        "blocks": blocks,
        "roots": roots,
        "footer": footer,
    }


def pack_av_object(
    name_idx: int,
    extras: list[int],
    flags: int,
    pos: tuple[float, float, float],
    rot: tuple[float, ...],
    scale: float,
) -> bytes:
    buf = bytearray()
    buf += struct.pack("<iI", name_idx, len(extras))
    for ex in extras:
        buf += struct.pack("<i", ex)
    buf += struct.pack("<iI", -1, flags)  # controller = -1
    buf += struct.pack("<3f", *pos)
    buf += struct.pack("<9f", *rot)
    buf += struct.pack("<f", scale)
    buf += struct.pack("<i", -1)  # collision = -1
    return bytes(buf)


def pack_node_block(
    name_idx: int,
    extras: list[int],
    flags: int,
    pos: tuple[float, float, float],
    rot: tuple[float, ...],
    scale: float,
    children: list[int],
) -> bytes:
    return pack_av_object(name_idx, extras, flags, pos, rot, scale) + struct.pack(
        f"<I{len(children)}iI", len(children), *children, 0
    )


def pack_bs_value_node(
    name_idx: int,
    pos: tuple[float, float, float],
    rot: tuple[float, ...],
    value: int,
    value_flags: int = 0x00,
    flags: int = 0x0008000E,
) -> bytes:
    # Exact 85-byte SSE BSValueNode layout verified against Skyrim - Meshes1.bsa.
    base = pack_node_block(
        name_idx=name_idx,
        extras=[],
        flags=flags,
        pos=pos,
        rot=rot,
        scale=1.0,
        children=[],
    )
    return base + struct.pack("<iB", value, value_flags)


def build_hawk_variant_nif(
    variant: HawkVariant,
    bsa_path: Path = DEFAULT_BSA,
    src_nif_parsed: dict | None = None,
) -> bytes:
    nif = src_nif_parsed if src_nif_parsed is not None else parse_nif(read_file_from_bsa(bsa_path, SOURCE_NIF_PATH))
    if nif["user_ver"] != 12 or nif["user_ver2"] != 100:
        raise ValueError(f"Expected SSE NIF user=12 user2=100, got {nif['user_ver']}/{nif['user_ver2']}")

    src_blocks = nif["blocks"]
    src_strings = nif["strings"]
    old_to_new = {old_idx: new_idx for new_idx, old_idx in enumerate(KEPT_OLD_INDICES)}
    addon_base_idx = len(KEPT_OLD_INDICES)
    addon_indices = [addon_base_idx + i for i in range(len(variant.addons))]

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

    new_blocks: list[tuple[str, bytes]] = []

    for old_idx in KEPT_OLD_INDICES:
        btype, bdata = src_blocks[old_idx]
        if old_idx == 0:
            assert btype == "BSFadeNode"
            root_children = [old_to_new[14], *addon_indices]
            new_data = pack_node_block(
                name_idx=intern(variant.root_name),
                extras=[old_to_new[1]],
                flags=0x000E,
                pos=(0.0, 0.0, 0.0),
                rot=IDENTITY_ROT,
                scale=1.0,
                children=root_children,
            )
            new_blocks.append((btype, new_data))
        elif old_idx == 1:
            assert btype == "BSXFlags"
            old_nidx, _old_val = struct.unpack_from("<iI", bdata, 0)
            new_blocks.append((btype, struct.pack("<iI", remap_str(old_nidx), variant.bsx_flags)))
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
                rot=IDENTITY_ROT,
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
            # Elemental self-illumination / specular tint (exact 100-byte SSE BSLightingShaderProperty layout):
            #   44..56: emissiveColor (3f), 56..60: emissiveMult (f)
            #   76..88: specularColor (3f), 88..92: specularStrength (f)
            (flags1,) = struct.unpack_from("<I", out, 16)
            struct.pack_into("<I", out, 16, flags1 | SHADER_FLAG_OWN_EMIT)
            struct.pack_into("<4f", out, 44, *variant.emissive_color, variant.emissive_mult)
            struct.pack_into("<4f", out, 76, *variant.specular_color, variant.specular_strength)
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

    for addon in variant.addons:
        new_blocks.append(
            (
                "BSValueNode",
                pack_bs_value_node(
                    name_idx=intern(addon.name),
                    pos=addon.pos,
                    rot=addon.rot,
                    value=addon.value,
                ),
            )
        )

    return pack_sse_nif(new_blocks, new_strings, "BuildHawkNif.py")


def pack_sse_nif(blocks: list[tuple[str, bytes]], strings: list[str], generator: str) -> bytes:
    # Collect unique block types in deterministic order of first appearance.
    type_list: list[str] = []
    type_to_idx: dict[str, int] = {}
    block_type_indices: list[int] = []
    for btype, _ in blocks:
        if btype not in type_to_idx:
            type_to_idx[btype] = len(type_list)
            type_list.append(btype)
        block_type_indices.append(type_to_idx[btype])

    out = bytearray()
    out += b"Gamebryo File Format, Version 20.2.0.7\n"
    out += struct.pack("<IBIII", 0x14020007, 1, 12, len(blocks), 100)
    for m in ("Firebird", generator, ""):
        mb = m.encode("latin1")
        out += struct.pack("<B", len(mb)) + mb
    out += struct.pack("<H", len(type_list))
    for t in type_list:
        tb = t.encode("latin1")
        out += struct.pack("<I", len(tb)) + tb
    for ti in block_type_indices:
        out += struct.pack("<H", ti)
    for _, bdata in blocks:
        out += struct.pack("<I", len(bdata))
    max_str = max((len(s) for s in strings), default=0)
    out += struct.pack("<II", len(strings), max_str)
    for s in strings:
        sb = s.encode("latin1")
        out += struct.pack("<I", len(sb)) + sb
    out += struct.pack("<I", 0)  # numGroups = 0
    for _, bdata in blocks:
        out += bdata
    out += struct.pack("<Ii", 1, 0)  # numRoots = 1, root = 0
    return bytes(out)


def build_hawk_nif(bsa_path: Path = DEFAULT_BSA) -> bytes:
    return build_hawk_variant_nif(VARIANTS_BY_KEY["fire"], bsa_path=bsa_path)


def verify_nif_blob(blob: bytes, variant: HawkVariant | None = None) -> list[str]:
    v = variant if variant is not None else VARIANTS_BY_KEY["fire"]
    errors: list[str] = []
    try:
        parsed = parse_nif(blob)
    except Exception as exc:
        return [f"Failed to parse {v.filename}: {exc}"]

    if parsed["user_ver"] != 12 or parsed["user_ver2"] != 100:
        errors.append(f"{v.filename}: expected SSE NIF user=12/user2=100, got {parsed['user_ver']}/{parsed['user_ver2']}")
    types = [t for t, _ in parsed["blocks"]]
    for forbidden in ("NiPathInterpolator", "NiTransformController", "NiTriShape", "bhkCollisionObject"):
        if forbidden in types:
            errors.append(f"{v.filename}: forbidden block type present: {forbidden}")
    if types.count("BSTriShape") != 5:
        errors.append(f"{v.filename}: expected 5 BSTriShape blocks, found {types.count('BSTriShape')}")
    shaders = [data for kind, data in parsed["blocks"] if kind == "BSLightingShaderProperty"]
    if len(shaders) != 5:
        errors.append(f"{v.filename}: expected an elemental material on each of the 5 mesh parts")
    expected_emission = struct.pack("<4f", *v.emissive_color, v.emissive_mult)
    expected_specular = struct.pack("<4f", *v.specular_color, v.specular_strength)
    for index, shader in enumerate(shaders):
        if (
            len(shader) != 100
            or not (struct.unpack_from("<I", shader, 16)[0] & SHADER_FLAG_OWN_EMIT)
            or shader[44:60] != expected_emission
            or shader[76:92] != expected_specular
        ):
            errors.append(f"{v.filename}: invalid elemental material on shader {index}")
    bsx = [data for kind, data in parsed["blocks"] if kind == "BSXFlags"]
    if len(bsx) != 1 or bsx[0][4:] != struct.pack("<I", v.bsx_flags):
        errors.append(f"{v.filename}: invalid BSX flags")
    if types.count("BSValueNode") != len(v.addons):
        errors.append(f"{v.filename}: expected {len(v.addons)} BSValueNode blocks, found {types.count('BSValueNode')}")
    strings = set(parsed["strings"])
    for req in (v.root_name,) + BASE_REQUIRED_NODES + tuple(a.name for a in v.addons):
        if req not in strings:
            errors.append(f"{v.filename}: missing required node string '{req}'")
    if "EditorMarker" in strings:
        errors.append(f"{v.filename}: EditorMarker must not be present")
    if parsed["footer"] != struct.pack("<Ii", 1, 0):
        errors.append(f"{v.filename}: unexpected NIF footer: {parsed['footer'].hex()}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Build deterministic Firebird/FrostBird/LightningBird hawk NIFs.")
    parser.add_argument("--bsa", type=Path, default=DEFAULT_BSA, help="Path to Skyrim - Meshes0.bsa")
    parser.add_argument("--output-dir", type=Path, default=MESH_OUT_DIR, help="Output directory for hawk NIFs")
    parser.add_argument("--check", action="store_true", help="Verify all 3 hawk NIFs structure and BSA sync")
    args = parser.parse_args()

    src_parsed = parse_nif(read_file_from_bsa(args.bsa, SOURCE_NIF_PATH)) if args.bsa.is_file() else None

    if args.check:
        failed = False
        for variant in HAWK_VARIANTS:
            out_path = args.output_dir / variant.filename
            if not out_path.is_file():
                print(f"[FAIL] Missing {out_path}", file=sys.stderr)
                failed = True
                continue
            actual = out_path.read_bytes()
            errs = verify_nif_blob(actual, variant)
            if errs:
                for e in errs:
                    print(f"[FAIL] {e}", file=sys.stderr)
                failed = True
                continue
            if src_parsed is not None:
                expected = build_hawk_variant_nif(variant, bsa_path=args.bsa, src_nif_parsed=src_parsed)
                if actual != expected:
                    print(
                        f"[FAIL] {out_path} is out of sync with tools/BuildHawkNif.py "
                        f"({len(actual)} vs {len(expected)} bytes)",
                        file=sys.stderr,
                    )
                    failed = True
                    continue
            print(
                f"[OK] {out_path} ({len(actual)} bytes, SSE user2=100, 5 BSTriShape, "
                f"{len(variant.addons)} BSValueNode)"
            )
        return 1 if failed else 0

    if src_parsed is None:
        print(f"[FAIL] Source BSA not found: {args.bsa}", file=sys.stderr)
        return 1

    args.output_dir.mkdir(parents=True, exist_ok=True)
    for variant in HAWK_VARIANTS:
        blob = build_hawk_variant_nif(variant, bsa_path=args.bsa, src_nif_parsed=src_parsed)
        errs = verify_nif_blob(blob, variant)
        if errs:
            for e in errs:
                print(f"[FAIL] {e}", file=sys.stderr)
            return 1
        out_path = args.output_dir / variant.filename
        out_path.write_bytes(blob)
        print(
            f"Generated {out_path} ({len(blob)} bytes, SSE user2=100, 5 BSTriShape, "
            f"{len(variant.addons)} BSValueNode)"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
