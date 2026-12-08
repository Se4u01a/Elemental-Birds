#!/usr/bin/env python3
"""Deterministic SSE NIF builder for Firebird's 3 elemental animated butterfly meshes.

Extracts vanilla skinned butterfly/moth meshes directly from Skyrim - Meshes0.bsa:
  - FireButterfly.nif      <- meshes\\critters\\moths\\crittermothmonarch.nif
  - FrostButterfly.nif     <- meshes\\critters\\moths\\crittermothblue.nif
  - LightningButterfly.nif <- meshes\\dlc01\\critters\\ancestormoth.nif

Strips BSBehaviorGraphExtraData, NiControllerManager (and its animation blocks), and
bhkCollisionObject while preserving the authentic 2-bone NiSkinInstance + NiSkinData +
NiSkinPartition deformation. Normalizes the two animated bone names across all 3 NIFs
to 'ButterflyBody' and 'ButterflyWingFlap', applies calibrated elemental emissive glow
matching FirebirdHawk/FrostBirdHawk/LightningBirdHawk with Double_Sided enabled and
Back_Lighting cleared, and attaches elemental BSValueNode particle trails
(AddOnNode05 / AddOnNode15 / AddOnNode33).

Also provides deterministic keyframe extraction from the vanilla NiTransformData tracks
(FlightLoop + LandingLoop) for baking into config/Firebird/Butterflies.json.
"""

from __future__ import annotations

import argparse
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

from BuildHawkNif import (
    ADDON15_ROT,
    DEFAULT_BSA,
    IDENTITY_ROT,
    MESH_OUT_DIR,
    SHADER_FLAG_OWN_EMIT,
    AddonSpec,
    pack_bs_value_node,
    pack_node_block,
    pack_sse_nif,
    parse_nif,
    read_file_from_bsa,
)

BODY_BONE_NAME = "ButterflyBody"
WING_BONE_NAME = "ButterflyWingFlap"

SHADER_FLAG2_DOUBLE_SIDED = 1 << 4      # 0x00000010 (wings visible from below & above)
SHADER_FLAG2_BACK_LIGHTING = 1 << 27    # 0x08000000 (cleared to match BuildHawkNif lighting)


@dataclass(frozen=True)
class ButterflyVariant:
    key: str
    filename: str
    root_name: str
    source_nif_path: str
    scale: float
    bsx_flags: int
    emissive_color: tuple[float, float, float]
    emissive_mult: float
    specular_color: tuple[float, float, float]
    specular_strength: float
    addons: tuple[AddonSpec, ...]
    kept_indices: tuple[int, ...]
    wrapper_idx: int
    body_bone_idx: int
    wing_bone_idx: int
    bsx_idx: int
    flight_body_data_idx: int
    flight_wing_data_idx: int
    landing_wing_data_idx: int
    rest_body_pos: tuple[float, float, float]


BUTTERFLY_VARIANTS: tuple[ButterflyVariant, ...] = (
    ButterflyVariant(
        key="fire",
        filename="FireButterfly.nif",
        root_name="FireButterfly",
        source_nif_path=r"meshes\critters\moths\crittermothmonarch.nif",
        scale=1.05,
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(1.00, 0.24, 0.02),
        emissive_mult=2.50,
        specular_color=(1.00, 0.50, 0.12),
        specular_strength=1.55,
        addons=(AddonSpec("AddOnNode05", 5, (0.0, -4.0, 0.0), IDENTITY_ROT),),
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
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(0.25, 0.85, 1.00),
        emissive_mult=3.50,
        specular_color=(0.75, 0.96, 1.00),
        specular_strength=1.50,
        addons=(AddonSpec("AddOnNode15", 15, (0.0, -4.0, 0.0), ADDON15_ROT),),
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
        bsx_flags=0x00000011,  # Animated | AddOn
        emissive_color=(0.36, 0.52, 1.00),
        emissive_mult=2.80,
        specular_color=(0.78, 0.86, 1.00),
        specular_strength=1.60,
        addons=(AddonSpec("AddOnNode33", 33, (0.0, -3.0, 0.0), IDENTITY_ROT),),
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

    return {
        "wingFlightHz": round(1.0 / wing_period, 3),
        "wingFlightZ": wing_flight_samples,
        "bodyFlightHz": round(1.0 / max(flight_body_keys[-1][0], 1.0), 3),
        "bodyFlightXYZ": body_flight_samples,
        "wingPerchedHz": 0.45,
        "wingPerchedZ": wing_landing_samples,
        "restBodyXYZ": [round(rx, 2), round(ry, 2), round(rz, 2)],
    }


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
    addon_base_idx = len(variant.kept_indices)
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

    for old_idx in variant.kept_indices:
        btype, bdata = src_blocks[old_idx]
        if old_idx == 0:
            assert btype == "BSFadeNode"
            _old_nidx, ne = struct.unpack_from("<iI", bdata, 0)
            bo = 8 + 4 * ne + 8 + 12 + 36 + 8
            (nc,) = struct.unpack_from("<I", bdata, bo)
            old_children = struct.unpack_from(f"<{nc}i", bdata, bo + 4)
            root_children = [old_to_new[c] for c in old_children if c in old_to_new] + addon_indices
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
            new_blocks.append((btype, struct.pack("<iI", remap_str(old_nidx), variant.bsx_flags)))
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
        elif btype in ("NiSkinData", "NiSkinPartition", "BSShaderTextureSet"):
            new_blocks.append((btype, bdata))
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
    bsx = [data for kind, data in parsed["blocks"] if kind == "BSXFlags"]
    if len(bsx) != 1 or bsx[0][4:] != struct.pack("<I", variant.bsx_flags):
        errors.append(f"{variant.filename}: invalid BSX flags")
    if types.count("BSValueNode") != len(variant.addons):
        errors.append(
            f"{variant.filename}: expected {len(variant.addons)} BSValueNode blocks, found {types.count('BSValueNode')}"
        )
    strings = set(parsed["strings"])
    for req in (variant.root_name, BODY_BONE_NAME, WING_BONE_NAME) + tuple(a.name for a in variant.addons):
        if req not in strings:
            errors.append(f"{variant.filename}: missing required node string '{req}'")
    if parsed["footer"] != struct.pack("<Ii", 1, 0):
        errors.append(f"{variant.filename}: unexpected NIF footer: {parsed['footer'].hex()}")
    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Build deterministic elemental butterfly SSE NIFs.")
    parser.add_argument("--bsa", type=Path, default=DEFAULT_BSA, help="Path to Skyrim - Meshes0.bsa")
    parser.add_argument("--output-dir", type=Path, default=MESH_OUT_DIR, help="Output directory for butterfly NIFs")
    parser.add_argument("--check", action="store_true", help="Verify all 3 butterfly NIFs structure and BSA sync")
    parser.add_argument("--dump-tracks", action="store_true", help="Print extracted baked animation tracks as JSON")
    args = parser.parse_args()

    if args.dump_tracks:
        import json

        tracks = {v.key: extract_baked_tracks(v, bsa_path=args.bsa) for v in BUTTERFLY_VARIANTS}
        print(json.dumps(tracks, indent=2))
        return 0

    has_bsa = args.bsa.is_file()
    if args.check:
        failed = False
        for variant in BUTTERFLY_VARIANTS:
            out_path = args.output_dir / variant.filename
            if not out_path.is_file():
                print(f"[FAIL] Missing {out_path}", file=sys.stderr)
                failed = True
                continue
            actual = out_path.read_bytes()
            errs = verify_butterfly_nif(actual, variant)
            if errs:
                for e in errs:
                    print(f"[FAIL] {e}", file=sys.stderr)
                failed = True
                continue
            if has_bsa:
                expected = build_butterfly_variant_nif(variant, bsa_path=args.bsa)
                if actual != expected:
                    print(
                        f"[FAIL] {out_path} is out of sync with tools/BuildButterflyNif.py "
                        f"({len(actual)} vs {len(expected)} bytes)",
                        file=sys.stderr,
                    )
                    failed = True
                    continue
            print(
                f"[OK] {out_path} ({len(actual)} bytes, SSE user2=100, skinned BSTriShape, "
                f"{len(variant.addons)} BSValueNode)"
            )
        return 1 if failed else 0

    if not has_bsa:
        print(f"[FAIL] Source BSA not found: {args.bsa}", file=sys.stderr)
        return 1

    args.output_dir.mkdir(parents=True, exist_ok=True)
    for variant in BUTTERFLY_VARIANTS:
        blob = build_butterfly_variant_nif(variant, bsa_path=args.bsa)
        errs = verify_butterfly_nif(blob, variant)
        if errs:
            for e in errs:
                print(f"[FAIL] {e}", file=sys.stderr)
            return 1
        out_path = args.output_dir / variant.filename
        out_path.write_bytes(blob)
        print(
            f"Generated {out_path} ({len(blob)} bytes, SSE user2=100, skinned BSTriShape, "
            f"{len(variant.addons)} BSValueNode)"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
