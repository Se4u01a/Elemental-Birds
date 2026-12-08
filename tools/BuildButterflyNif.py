#!/usr/bin/env python3
"""Build Firebird's three animated butterfly meshes and elemental wing textures.

Extracts vanilla skinned butterfly/moth meshes directly from Skyrim - Meshes0.bsa:
  - FireButterfly.nif      <- meshes\\critters\\moths\\crittermothmonarch.nif
  - FrostButterfly.nif     <- meshes\\critters\\moths\\crittermothblue.nif
  - LightningButterfly.nif <- meshes\\dlc01\\critters\\ancestormoth.nif

Strips BSBehaviorGraphExtraData, NiControllerManager (and its animation blocks), and
bhkCollisionObject while preserving the authentic 2-bone NiSkinInstance + NiSkinData +
NiSkinPartition deformation. Normalizes the two animated bone names across all 3 NIFs
to 'ButterflyBody' and 'ButterflyWingFlap', links a recolored DDS for each variant,
and applies low elemental emission with Double_Sided enabled and Back_Lighting cleared.

Also provides deterministic keyframe extraction from the vanilla NiTransformData tracks
(FlightLoop + LandingLoop) for baking into config/Firebird/Butterflies.json.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass
from functools import cache
from pathlib import Path

from BuildHawkNif import (
    DEFAULT_BSA,
    IDENTITY_ROT,
    MESH_OUT_DIR,
    SHADER_FLAG_OWN_EMIT,
    pack_node_block,
    pack_sse_nif,
    parse_nif,
    read_file_from_bsa,
)

BODY_BONE_NAME = "ButterflyBody"
WING_BONE_NAME = "ButterflyWingFlap"
TEXTURE_OUT_DIR = MESH_OUT_DIR.parents[1] / "textures" / "Firebird"

SHADER_FLAG2_DOUBLE_SIDED = 1 << 4      # 0x00000010 (wings visible from below & above)
SHADER_FLAG2_BACK_LIGHTING = 1 << 27    # 0x08000000 (cleared to match BuildHawkNif lighting)


@dataclass(frozen=True)
class ButterflyVariant:
    key: str
    filename: str
    root_name: str
    source_nif_path: str
    scale: float
    texture_archive: str
    palette: tuple[tuple[int, int, int], ...]
    emissive_color: tuple[float, float, float]
    emissive_mult: float
    specular_color: tuple[float, float, float]
    specular_strength: float
    kept_indices: tuple[int, ...]
    wrapper_idx: int
    body_bone_idx: int
    wing_bone_idx: int
    bsx_idx: int
    flight_body_data_idx: int
    flight_wing_data_idx: int
    landing_wing_data_idx: int
    rest_body_pos: tuple[float, float, float]

    @property
    def texture_name(self) -> str:
        return f"{self.root_name}.dds"

    @property
    def texture_path(self) -> str:
        return rf"textures\Firebird\{self.texture_name}"


BUTTERFLY_VARIANTS: tuple[ButterflyVariant, ...] = (
    ButterflyVariant(
        key="fire",
        filename="FireButterfly.nif",
        root_name="FireButterfly",
        source_nif_path=r"meshes\critters\moths\crittermothmonarch.nif",
        scale=1.05,
        texture_archive="Skyrim - Textures4.bsa",
        palette=((34, 5, 6), (199, 38, 8), (255, 158, 53)),
        emissive_color=(1.00, 0.28, 0.05),
        emissive_mult=0.45,
        specular_color=(1.00, 0.50, 0.12),
        specular_strength=1.55,
        kept_indices=(0, 2, 23, 24, 28, 29, 30, 31, 32, 33, 34),
        wrapper_idx=23,
        body_bone_idx=24,
        wing_bone_idx=28,
        bsx_idx=2,
        flight_body_data_idx=7,
        flight_wing_data_idx=9,
        landing_wing_data_idx=15,
        rest_body_pos=(0.0, -0.45, 1.06),
    ),
    ButterflyVariant(
        key="frost",
        filename="FrostButterfly.nif",
        root_name="FrostButterfly",
        source_nif_path=r"meshes\critters\moths\crittermothblue.nif",
        scale=0.78,
        texture_archive="Skyrim - Textures4.bsa",
        palette=((9, 21, 49), (32, 151, 221), (149, 238, 255)),
        emissive_color=(0.18, 0.75, 1.00),
        emissive_mult=0.52,
        specular_color=(0.75, 0.96, 1.00),
        specular_strength=1.50,
        kept_indices=(0, 2, 23, 24, 28, 29, 30, 31, 32, 33, 34),
        wrapper_idx=23,
        body_bone_idx=24,
        wing_bone_idx=28,
        bsx_idx=2,
        flight_body_data_idx=7,
        flight_wing_data_idx=9,
        landing_wing_data_idx=15,
        rest_body_pos=(0.0, -0.37, 0.44),
    ),
    ButterflyVariant(
        key="lightning",
        filename="LightningButterfly.nif",
        root_name="LightningButterfly",
        source_nif_path=r"meshes\dlc01\critters\ancestormoth.nif",
        scale=1.45,
        texture_archive="Skyrim - Textures3.bsa",
        palette=((21, 10, 59), (106, 59, 217), (180, 163, 255)),
        emissive_color=(0.36, 0.20, 1.00),
        emissive_mult=0.58,
        specular_color=(0.78, 0.86, 1.00),
        specular_strength=1.60,
        kept_indices=(0, 2, 22, 23, 24, 25, 26, 27, 31, 32, 33),
        wrapper_idx=22,
        body_bone_idx=27,
        wing_bone_idx=31,
        bsx_idx=2,
        flight_body_data_idx=7,
        flight_wing_data_idx=9,
        landing_wing_data_idx=14,
        rest_body_pos=(0.0, 0.0, 0.0),
    ),
)

VARIANTS_BY_KEY = {v.key: v for v in BUTTERFLY_VARIANTS}


def decode_translation_keys(data: bytes) -> list[tuple[float, float, float, float]]:
    """Decode linear NiTransformData translation keyframes [(t, x, y, z), ...]."""
    (nrot,) = struct.unpack_from("<I", data, 0)
    if nrot != 0:
        raise ValueError(f"Expected 0 rotation keys in butterfly NiTransformData, got {nrot}")
    (ntrans,) = struct.unpack_from("<I", data, 4)
    if ntrans == 0:
        return []
    (_ttype,) = struct.unpack_from("<I", data, 8)
    off = 12
    keys: list[tuple[float, float, float, float]] = []
    for _ in range(ntrans):
        t, x, y, z = struct.unpack_from("<4f", data, off)
        off += 16
        keys.append((t, x, y, z))
    return keys


def sample_keys_uniform(
    keys: list[tuple[float, float, float, float]],
    num_samples: int,
    duration: float | None = None,
) -> list[tuple[float, float, float]]:
    """Resample piecewise-linear (t, x, y, z) keys onto uniform cycle samples."""
    if not keys or num_samples <= 0:
        return []
    t_start = keys[0][0]
    t_end = (t_start + duration) if duration is not None else keys[-1][0]
    span = max(t_end - t_start, 1e-5)
    out: list[tuple[float, float, float]] = []
    cursor = 0
    for i in range(num_samples):
        t = t_start + (span * i) / num_samples
        while cursor + 1 < len(keys) and keys[cursor + 1][0] < t:
            cursor += 1
        if cursor + 1 >= len(keys):
            _, x, y, z = keys[-1]
            out.append((x, y, z))
        else:
            t0, x0, y0, z0 = keys[cursor]
            t1, x1, y1, z1 = keys[cursor + 1]
            u = 0.0 if t1 <= t0 else max(0.0, min(1.0, (t - t0) / (t1 - t0)))
            out.append((x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, z0 + (z1 - z0) * u))
    return out


def extract_baked_tracks(variant: ButterflyVariant, bsa_path: Path = DEFAULT_BSA) -> dict:
    """Extract uniform FlightLoop & LandingLoop translation samples from the source BSA NIF."""
    nif = parse_nif(read_file_from_bsa(bsa_path, variant.source_nif_path))
    blocks = nif["blocks"]

    flight_wing_keys = decode_translation_keys(blocks[variant.flight_wing_data_idx][1])
    flight_body_keys = decode_translation_keys(blocks[variant.flight_body_data_idx][1])
    landing_wing_keys = decode_translation_keys(blocks[variant.landing_wing_data_idx][1])

    # Extract 1 full clean flap cycle from FlightLoop wing keys (first trough-to-trough ~0.267s..0.300s).
    # For monarch: 0.0..0.267s; for blue/ancestormoth: 0.0..0.300s.
    wing_period = 0.267 if variant.key == "fire" else 0.300
    wing_flight_samples = [
        round(pt[2], 2) for pt in sample_keys_uniform(flight_wing_keys, 12, duration=wing_period)
    ]

    # Body figure-8 flutter scaled down gently (0.35x) so perched/homing trajectory stays readable
    # while keeping unmistakable organic butterfly bobbing.
    rx, ry, rz = variant.rest_body_pos
    body_flight_samples = [
        [
            round(rx + (pt[0] - rx) * 0.30, 2),
            round(ry + (pt[1] - ry) * 0.30, 2),
            round(rz + (pt[2] - rz) * 0.45, 2),
        ]
        for pt in sample_keys_uniform(flight_body_keys, 24)
    ]

    # LandingLoop gentle breathing flutter (wings slowly open/close above body).
    wing_landing_samples = [
        round(pt[2], 2) for pt in sample_keys_uniform(landing_wing_keys, 16)
    ]

    wing_armed_samples = [
        wing_flight_samples[0],
        wing_flight_samples[2],
        wing_flight_samples[4],
        max(wing_flight_samples),
        wing_flight_samples[8],
        wing_flight_samples[10],
    ]

    return {
        "wingFlightHz": round(1.0 / wing_period, 3),
        "wingFlightZ": wing_flight_samples,
        "bodyFlightHz": round(1.0 / max(flight_body_keys[-1][0], 1.0), 3),
        "bodyFlightXYZ": body_flight_samples,
        "wingPerchedHz": 0.45,
        "wingPerchedZ": wing_landing_samples,
        "wingArmedHz": 11.0,
        "wingArmedZ": wing_armed_samples,
        "restBodyXYZ": [round(rx, 2), round(ry, 2), round(rz, 2)],
    }


def texture_paths(data: bytes) -> list[bytes]:
    (count,) = struct.unpack_from("<I", data)
    offset = 4
    paths = []
    for _ in range(count):
        (length,) = struct.unpack_from("<I", data, offset)
        start = offset + 4
        offset = start + length
        paths.append(data[start:offset])
    if offset != len(data):
        raise ValueError("Invalid BSShaderTextureSet size")
    return paths


def dds_block_size(blob: bytes) -> int:
    if len(blob) < 128 or blob[:8] != b"DDS " + struct.pack("<I", 124):
        raise ValueError("Invalid DDS header")
    fourcc = blob[84:88]
    block_size = {b"DXT1": 8, b"DXT5": 16}.get(fourcc)
    if block_size is None:
        raise ValueError(f"Expected DXT1 or DXT5, got {fourcc!r}")
    height, width, _pitch, _depth, mips = struct.unpack_from("<5I", blob, 12)
    if min(width, height) == 0 or not 1 <= mips <= max(width, height).bit_length():
        raise ValueError("Invalid DDS dimensions or mip count")
    expected_size = 128
    for _ in range(mips):
        expected_size += ((width + 3) // 4) * ((height + 3) // 4) * block_size
        width, height = max(1, width // 2), max(1, height // 2)
    if len(blob) != expected_size:
        raise ValueError(f"Invalid DDS size: {len(blob)} bytes, expected {expected_size}")
    return block_size


def build_butterfly_variant_texture(variant: ButterflyVariant, source_mesh: dict, data_dir: Path) -> bytes:
    source_set = next(data for kind, data in source_mesh["blocks"] if kind == "BSShaderTextureSet")
    source_path = texture_paths(source_set)[0].decode("ascii").lower()
    source = read_file_from_bsa(data_dir / variant.texture_archive, source_path)
    block_size = dds_block_size(source)

    @cache
    def recolor(endpoint: int) -> int:
        r = (endpoint >> 11) / 31.0
        g = ((endpoint >> 5) & 63) / 63.0
        b = (endpoint & 31) / 31.0
        level = (0.299 * r + 0.587 * g + 0.114 * b) * 2.0
        segment = min(int(level), 1)
        weight = level - segment
        low, high = variant.palette[segment:segment + 2]
        red, green, blue = (
            round((a + (z - a) * weight) * bits / 255)
            for a, z, bits in zip(low, high, (31, 63, 31), strict=True)
        )
        return (red << 11) | (green << 5) | blue

    output = bytearray(source)
    # In DXT5 the last 8 bytes of each block hold the colors and the alpha block stays byte-identical.
    for offset in range(128 + block_size - 8, len(source), block_size):
        old_a, old_b, indices = struct.unpack_from("<HHI", source, offset)
        a, b = recolor(old_a), recolor(old_b)
        if block_size == 8 and (old_a > old_b) != (a > b):
            # DXT1 endpoint order selects the palette mode. Preserve it and remap selectors if we swap.
            if a == b:
                a, b = (a, a - 1) if a > 0 else (1, 0)
            else:
                a, b = b, a
                indices ^= 0x55555555 if old_a > old_b else (~(indices >> 1) & 0x55555555)
        struct.pack_into("<HHI", output, offset, a, b, indices)
    return bytes(output)


def build_butterfly_variant_nif(
    variant: ButterflyVariant,
    bsa_path: Path = DEFAULT_BSA,
    src_nif_parsed: dict | None = None,
) -> bytes:
    nif = (
        src_nif_parsed
        if src_nif_parsed is not None
        else parse_nif(read_file_from_bsa(bsa_path, variant.source_nif_path))
    )
    if nif["user_ver"] != 12 or nif["user_ver2"] != 100:
        raise ValueError(f"Expected SSE NIF user=12 user2=100, got {nif['user_ver']}/{nif['user_ver2']}")

    src_blocks = nif["blocks"]
    src_strings = nif["strings"]
    old_to_new = {old_idx: new_idx for new_idx, old_idx in enumerate(variant.kept_indices)}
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

    for old_idx in variant.kept_indices:
        btype, bdata = src_blocks[old_idx]
        if old_idx == 0:
            assert btype == "BSFadeNode"
            _old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            bo = 8 + 4 * ne + 8 + 12 + 36 + 8
            (nc,) = struct.unpack_from("<I", bdata, bo)
            old_children = struct.unpack_from(f"<{nc}i", bdata, bo + 4)
            root_children = [old_to_new[c] for c in old_children if c in old_to_new]
            new_data = pack_node_block(
                name_idx=intern(variant.root_name),
                extras=[old_to_new[variant.bsx_idx]],
                flags=0x000E,
                pos=(0.0, 0.0, 0.0),
                rot=IDENTITY_ROT,
                scale=1.0,
                children=root_children,
            )
            new_blocks.append((btype, new_data))
        elif old_idx == variant.bsx_idx:
            assert btype == "BSXFlags"
            old_nidx, _old_val = struct.unpack_from("<iI", bdata, 0)
            new_blocks.append((btype, struct.pack("<iI", remap_str(old_nidx), 0x1)))  # Animated
        elif btype == "NiNode":
            old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            bo = 8 + 4 * ne
            _ctrl, flg = struct.unpack_from("<iI", bdata, bo)
            bo += 8
            pos = struct.unpack_from("<3f", bdata, bo)
            bo += 12
            rot = struct.unpack_from("<9f", bdata, bo)
            bo += 36
            (scale,) = struct.unpack_from("<f", bdata, bo)
            bo += 4
            _coll, nc = struct.unpack_from("<iI", bdata, bo)
            bo += 8
            old_children = struct.unpack_from(f"<{nc}i", bdata, bo)
            new_children = [old_to_new[c] for c in old_children if c in old_to_new]

            name_override: str | None = None
            node_scale = scale
            if old_idx == variant.wrapper_idx:
                node_scale = variant.scale
            elif old_idx == variant.body_bone_idx:
                name_override = BODY_BONE_NAME
            elif old_idx == variant.wing_bone_idx:
                name_override = WING_BONE_NAME

            new_data = pack_node_block(
                name_idx=remap_str(old_nidx, name_override),
                extras=[],
                flags=flg,
                pos=pos,
                rot=rot,
                scale=node_scale,
                children=new_children,
            )
            new_blocks.append((btype, new_data))
        elif btype == "BSTriShape":
            out = bytearray(bdata)
            old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            assert ne == 0
            struct.pack_into("<i", out, 0, remap_str(old_nidx))
            # Clear controller (-1) and collision (-1) explicitly.
            struct.pack_into("<i", out, 8, -1)
            struct.pack_into("<i", out, 68, -1)
            bo = 88
            skin, shader, alpha = struct.unpack_from("<iii", bdata, bo)
            new_skin = old_to_new[skin] if skin >= 0 else -1
            new_shader = old_to_new[shader] if shader >= 0 else -1
            new_alpha = old_to_new[alpha] if alpha >= 0 else -1
            struct.pack_into("<iii", out, bo, new_skin, new_shader, new_alpha)
            new_blocks.append((btype, bytes(out)))
        elif btype == "NiSkinInstance":
            data_ref, part_ref, skel_ref, nb = struct.unpack_from("<iiiI", bdata, 0)
            old_bones = struct.unpack_from(f"<{nb}i", bdata, 16)
            new_bones = [old_to_new[b] for b in old_bones]
            new_data = struct.pack(
                f"<iiiI{nb}i",
                old_to_new[data_ref],
                old_to_new[part_ref],
                old_to_new[skel_ref],
                nb,
                *new_bones,
            )
            new_blocks.append((btype, new_data))
        elif btype in ("NiSkinData", "NiSkinPartition"):
            new_blocks.append((btype, bdata))
        elif btype == "BSShaderTextureSet":
            paths = texture_paths(bdata)
            paths[0] = variant.texture_path.encode("ascii")
            paths[7] = b""  # Backlight mask
            texture_set = struct.pack("<I", len(paths)) + b"".join(struct.pack("<I", len(p)) + p for p in paths)
            new_blocks.append((btype, texture_set))
        elif btype == "BSLightingShaderProperty":
            out = bytearray(bdata)
            _st, old_nidx, ne = struct.unpack_from("<IiI", bdata, 0)
            assert ne == 0
            struct.pack_into("<i", out, 4, remap_str(old_nidx))
            struct.pack_into("<i", out, 12, -1)  # controller = -1
            (old_texset,) = struct.unpack_from("<i", bdata, 40)
            struct.pack_into("<i", out, 40, old_to_new[old_texset] if old_texset >= 0 else -1)
            flags1, flags2 = struct.unpack_from("<II", out, 16)
            flags1 |= SHADER_FLAG_OWN_EMIT
            flags2 = (flags2 | SHADER_FLAG2_DOUBLE_SIDED) & ~SHADER_FLAG2_BACK_LIGHTING
            struct.pack_into("<II", out, 16, flags1, flags2)
            struct.pack_into("<4f", out, 44, *variant.emissive_color, variant.emissive_mult)
            struct.pack_into("<4f", out, 76, *variant.specular_color, variant.specular_strength)
            new_blocks.append((btype, bytes(out)))
        else:
            raise ValueError(f"Unexpected block type {btype} at old index {old_idx}")

    return pack_sse_nif(new_blocks, new_strings, "BuildButterflyNif.py")


def verify_butterfly_nif(blob: bytes, variant: ButterflyVariant) -> list[str]:
    errors: list[str] = []
    try:
        parsed = parse_nif(blob)
    except Exception as exc:
        return [f"Failed to parse {variant.filename}: {exc}"]

    if parsed["user_ver"] != 12 or parsed["user_ver2"] != 100:
        errors.append(
            f"{variant.filename}: expected SSE NIF user=12/user2=100, got {parsed['user_ver']}/{parsed['user_ver2']}"
        )
    types = [t for t, _ in parsed["blocks"]]
    for forbidden in (
        "BSBehaviorGraphExtraData",
        "NiControllerManager",
        "NiControllerSequence",
        "NiTransformInterpolator",
        "bhkCollisionObject",
        "BSValueNode",
    ):
        if forbidden in types:
            errors.append(f"{variant.filename}: forbidden block type present: {forbidden}")
    if types.count("BSTriShape") != 1:
        errors.append(f"{variant.filename}: expected 1 BSTriShape block, found {types.count('BSTriShape')}")
    if types.count("NiSkinInstance") != 1 or types.count("NiSkinData") != 1 or types.count("NiSkinPartition") != 1:
        errors.append(f"{variant.filename}: skinned butterfly blocks missing")
    shaders = [data for kind, data in parsed["blocks"] if kind == "BSLightingShaderProperty"]
    expected_emission = struct.pack("<4f", *variant.emissive_color, variant.emissive_mult)
    expected_specular = struct.pack("<4f", *variant.specular_color, variant.specular_strength)
    if (
        len(shaders) != 1
        or len(shaders[0]) != 100
        or not (struct.unpack_from("<I", shaders[0], 16)[0] & SHADER_FLAG_OWN_EMIT)
        or not (struct.unpack_from("<I", shaders[0], 20)[0] & SHADER_FLAG2_DOUBLE_SIDED)
        or (struct.unpack_from("<I", shaders[0], 20)[0] & SHADER_FLAG2_BACK_LIGHTING) != 0
        or shaders[0][44:60] != expected_emission
        or shaders[0][76:92] != expected_specular
    ):
        errors.append(f"{variant.filename}: invalid elemental shader material")
    try:
        (textures,) = [data for kind, data in parsed["blocks"] if kind == "BSShaderTextureSet"]
        paths = texture_paths(textures)
        if len(paths) != 9 or paths[0] != variant.texture_path.encode("ascii") or not paths[1] or paths[7]:
            errors.append(f"{variant.filename}: invalid diffuse texture, normal map or backlight mask")
    except (ValueError, struct.error) as error:
        errors.append(f"{variant.filename}: invalid BSShaderTextureSet: {error}")
    bsx = [data for kind, data in parsed["blocks"] if kind == "BSXFlags"]
    if len(bsx) != 1 or bsx[0][4:] != struct.pack("<I", 0x1):
        errors.append(f"{variant.filename}: invalid BSX flags")
    strings = set(parsed["strings"])
    for req in (variant.root_name, BODY_BONE_NAME, WING_BONE_NAME):
        if req not in strings:
            errors.append(f"{variant.filename}: missing required node string '{req}'")
    if parsed["footer"] != struct.pack("<Ii", 1, 0):
        errors.append(f"{variant.filename}: unexpected NIF footer: {parsed['footer'].hex()}")
    return errors


def check_butterfly_assets(
    variant: ButterflyVariant,
    mesh_dir: Path,
    texture_dir: Path,
    mesh_archive: Path,
) -> list[str]:
    mesh_path = mesh_dir / variant.filename
    texture_path = texture_dir / variant.texture_name
    missing = [f"Missing {path}" for path in (mesh_path, texture_path) if not path.is_file()]
    if missing:
        return missing
    mesh = mesh_path.read_bytes()
    texture = texture_path.read_bytes()
    errors = verify_butterfly_nif(mesh, variant)
    try:
        dds_block_size(texture)
        if mesh_archive.is_file():
            source_mesh = parse_nif(read_file_from_bsa(mesh_archive, variant.source_nif_path))
            if mesh != build_butterfly_variant_nif(variant, src_nif_parsed=source_mesh):
                errors.append(f"{mesh_path} is out of sync with BuildButterflyNif.py")
            if (mesh_archive.parent / variant.texture_archive).is_file() and texture != build_butterfly_variant_texture(
                variant, source_mesh, mesh_archive.parent
            ):
                errors.append(f"{texture_path} is out of sync with BuildButterflyNif.py")
    except (OSError, ValueError, struct.error) as error:
        errors.append(f"Cannot verify {variant.root_name} assets: {error}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Build deterministic elemental butterfly SSE NIFs and DDS textures.")
    parser.add_argument("--bsa", type=Path, default=DEFAULT_BSA, help="Path to Skyrim - Meshes0.bsa, beside the texture archives")
    parser.add_argument("--output-dir", type=Path, default=MESH_OUT_DIR, help="Output directory for butterfly NIFs")
    parser.add_argument("--texture-output-dir", type=Path, default=TEXTURE_OUT_DIR, help="Output directory for elemental DDS textures")
    parser.add_argument("--check", action="store_true", help="Verify butterfly NIFs, DDS textures and BSA sync")
    parser.add_argument("--dump-tracks", action="store_true", help="Print extracted baked animation tracks as JSON")
    args = parser.parse_args()

    if args.dump_tracks:
        import json

        tracks = {v.key: extract_baked_tracks(v, bsa_path=args.bsa) for v in BUTTERFLY_VARIANTS}
        print(json.dumps(tracks, indent=2))
        return 0

    if args.check:
        failed = False
        for variant in BUTTERFLY_VARIANTS:
            errors = check_butterfly_assets(variant, args.output_dir, args.texture_output_dir, args.bsa)
            if errors:
                for error in errors:
                    print(f"[FAIL] {error}", file=sys.stderr)
                failed = True
            else:
                print(f"[OK] {variant.filename} and {variant.texture_name}")
        return 1 if failed else 0

    args.output_dir.mkdir(parents=True, exist_ok=True)
    args.texture_output_dir.mkdir(parents=True, exist_ok=True)
    for variant in BUTTERFLY_VARIANTS:
        try:
            source_mesh = parse_nif(read_file_from_bsa(args.bsa, variant.source_nif_path))
            mesh = build_butterfly_variant_nif(variant, src_nif_parsed=source_mesh)
            texture = build_butterfly_variant_texture(variant, source_mesh, args.bsa.parent)
        except (OSError, ValueError, struct.error) as error:
            print(f"[FAIL] Cannot build {variant.root_name}: {error}", file=sys.stderr)
            return 1
        errors = verify_butterfly_nif(mesh, variant)
        if errors:
            for error in errors:
                print(f"[FAIL] {error}", file=sys.stderr)
            return 1
        (args.output_dir / variant.filename).write_bytes(mesh)
        (args.texture_output_dir / variant.texture_name).write_bytes(texture)
        print(f"Generated {variant.filename} ({len(mesh)} bytes) and {variant.texture_name} ({len(texture)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
