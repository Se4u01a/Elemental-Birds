#!/usr/bin/env python3
"""Deterministic SSE NIF + frost-tinted DDS builder for Firebird's Frost Owl.

Converts the Barn Owl LE mesh (owl1go.nif, user2=83, NiTriShape + NiSkinInstance) and
DXT5 textures (owl.dds, owl_n.dds) from the local Barn Owls asset into clean, standalone,
crash-free Skyrim SE/AE/VR assets:
  - content/meshes/Firebird/FrostOwl.nif
      * Native SSE user=12 / user2=100 (zero LE NiTriShape, zero NiPathInterpolator,
        zero bhkCollisionObject, zero EditorMarker)
      * Skinned BSTriShape ("FrostOwlBody") with NiSkinInstance + NiSkinData + SSE
        NiSkinPartition (vdesc 0x0005B0007065040A, 40 B/vert, matching vanilla SSE)
      * Rigid BSTriShape ("FrostOwlEyes", vdesc 0x0003B00007650408) with glowing cyan eyes
      * 5 hierarchical bones (OwlBody -> OwlWingLInner -> OwlWingLOuter,
        OwlWingRInner -> OwlWingROuter) with artist-preserved body/tail mask and
        rebuilt symmetric smooth left/right wing weights
  - content/textures/Firebird/FrostOwl.dds   (1024x1024 DXT5, frost-tinted)
  - content/textures/Firebird/FrostOwl_n.dds (1024x1024 DXT5, normal map)
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
from pathlib import Path

ARCHIVE_DIR = Path(__file__).resolve().parent
ROOT = ARCHIVE_DIR.parent.parent
TOOLS_DIR = ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from BuildHawkNif import pack_node_block, parse_nif

DEFAULT_SRC_DIR = (
    ROOT
    / "barn owls (se-ae)-161267-1-1760188473"
    / "Barn Owls (SE)"
    / "Data"
)
DEFAULT_SRC_NIF = DEFAULT_SRC_DIR / "Meshes" / "Mihail Monsters and Animals" / "Chicken" / "Owl" / "owl1go.nif"
DEFAULT_SRC_DIFFUSE = DEFAULT_SRC_DIR / "Textures" / "Mihail Monsters and Animals" / "Chicken" / "owl" / "owl.dds"
DEFAULT_SRC_NORMAL = DEFAULT_SRC_DIR / "Textures" / "Mihail Monsters and Animals" / "Chicken" / "owl" / "owl_n.dds"

DEFAULT_OUT_NIF = ARCHIVE_DIR / "FrostOwl.nif"
DEFAULT_OUT_DIFFUSE = ARCHIVE_DIR / "FrostOwl.dds"
DEFAULT_OUT_NORMAL = ARCHIVE_DIR / "FrostOwl_n.dds"

TEX_DIFFUSE_PATH = "textures\\Firebird\\FrostOwl.dds"
TEX_NORMAL_PATH = "textures\\Firebird\\FrostOwl_n.dds"

# Final scale matching FirebirdHawk.nif wingspan (~124 units vs 132 units).
OWL_SCALE = 0.65

# Exact vanilla SSE vertex descriptors verified against Skyrim - Meshes0.bsa
# (slaughterfish.nif for skinned, fchawknonest.nif for rigid).
VDESC_SKINNED = 0x0005B0007065040A  # 40 B/vert: pos3f + btx1f + uv2h + n4b + t4b + w4h + bi4b
VDESC_RIGID_VC = 0x0003B00007650408  # 32 B/vert: pos3f + btx1f + uv2h + n4b + t4b + vc4b

# Hierarchical bone rest poses (world positions in FrostOwl space, all scale=1.0, rot=I).
BONE_BODY = "OwlBody"
BONE_L_INNER = "OwlWingLInner"
BONE_L_OUTER = "OwlWingLOuter"
BONE_R_INNER = "OwlWingRInner"
BONE_R_OUTER = "OwlWingROuter"

REQUIRED_NODES = (
    "FrostOwl",
    BONE_BODY,
    BONE_L_INNER,
    BONE_L_OUTER,
    BONE_R_INNER,
    BONE_R_OUTER,
)

# Local offsets for hierarchical wing joints:
#   OwlBody        world (  0.0, 0.0, 0.0)
#   OwlWingLInner  world (-14.0, 0.0, 1.5)  local (-14.0, 0.0, 1.5)
#   OwlWingLOuter  world (-36.0, 0.0, 1.5)  local (-22.0, 0.0, 0.0)
#   OwlWingRInner  world (+14.0, 0.0, 1.5)  local (+14.0, 0.0, 1.5)
#   OwlWingROuter  world (+36.0, 0.0, 1.5)  local (+22.0, 0.0, 0.0)
BONE_LOCAL_POS = {
    BONE_BODY: (0.0, 0.0, 0.0),
    BONE_L_INNER: (-14.0, 0.0, 1.5),
    BONE_L_OUTER: (-22.0, 0.0, 0.0),
    BONE_R_INNER: (14.0, 0.0, 1.5),
    BONE_R_OUTER: (22.0, 0.0, 0.0),
}
BONE_WORLD_POS = {
    BONE_BODY: (0.0, 0.0, 0.0),
    BONE_L_INNER: (-14.0, 0.0, 1.5),
    BONE_L_OUTER: (-36.0, 0.0, 1.5),
    BONE_R_INNER: (14.0, 0.0, 1.5),
    BONE_R_OUTER: (36.0, 0.0, 1.5),
}
SKIN_BONE_ORDER = (BONE_BODY, BONE_L_INNER, BONE_L_OUTER, BONE_R_INNER, BONE_R_OUTER)

# Smoothstep transition across wrist joint (|X| = 36.0).
WRIST_BLEND_START = 31.0
WRIST_BLEND_END = 42.0


def clamp(val: float, lo: float, hi: float) -> float:
    return lo if val < lo else (hi if val > hi else val)


def smoothstep(t: float) -> float:
    x = clamp(t, 0.0, 1.0)
    return x * x * (3.0 - 2.0 * x)


def enc_snorm_u8(val: float) -> int:
    return int(round((clamp(val, -1.0, 1.0) + 1.0) * 127.5))


def normalize3(v: tuple[float, float, float]) -> tuple[float, float, float]:
    ln = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if ln < 1e-8:
        return (0.0, 0.0, 1.0)
    return (v[0] / ln, v[1] / ln, v[2] / ln)


def rot_vec(rot: tuple[float, ...], v: tuple[float, float, float]) -> tuple[float, float, float]:
    return (
        rot[0] * v[0] + rot[1] * v[1] + rot[2] * v[2],
        rot[3] * v[0] + rot[4] * v[1] + rot[5] * v[2],
        rot[6] * v[0] + rot[7] * v[1] + rot[8] * v[2],
    )


def compute_bounding_sphere(pts: list[tuple[float, float, float]]) -> tuple[float, float, float, float]:
    if not pts:
        return (0.0, 0.0, 0.0, 0.0)
    min_x = min(p[0] for p in pts)
    max_x = max(p[0] for p in pts)
    min_y = min(p[1] for p in pts)
    max_y = max(p[1] for p in pts)
    min_z = min(p[2] for p in pts)
    max_z = max(p[2] for p in pts)
    cx = 0.5 * (min_x + max_x)
    cy = 0.5 * (min_y + max_y)
    cz = 0.5 * (min_z + max_z)
    r_sq = max((p[0] - cx) ** 2 + (p[1] - cy) ** 2 + (p[2] - cz) ** 2 for p in pts)
    return (cx, cy, cz, math.sqrt(r_sq))


def parse_le_trishape_data(d: bytes) -> dict:
    _gid, nverts, _keep, _comp, has_v = struct.unpack_from("<IHBB?", d, 0)
    if not has_v:
        raise ValueError("Source NiTriShapeData has no vertices")
    off = 9
    verts = [struct.unpack_from("<3f", d, off + k * 12) for k in range(nverts)]
    off += nverts * 12
    bs_vec, _mat_crc, has_n = struct.unpack_from("<HI?", d, off)
    off += 7
    if not has_n or (bs_vec & 0x1000) == 0:
        raise ValueError(f"Expected normals and tangents in NiTriShapeData (has_n={has_n}, bs_vec=0x{bs_vec:x})")
    norms = [struct.unpack_from("<3f", d, off + k * 12) for k in range(nverts)]
    off += nverts * 12
    tangs = [struct.unpack_from("<3f", d, off + k * 12) for k in range(nverts)]
    off += nverts * 12
    bitangs = [struct.unpack_from("<3f", d, off + k * 12) for k in range(nverts)]
    off += nverts * 12
    off += 16  # bounding sphere
    has_vc = d[off]
    off += 1
    if has_vc:
        off += nverts * 16
    uv_sets = bs_vec & 0x3F
    if uv_sets < 1:
        raise ValueError("Expected UV set in NiTriShapeData")
    uvs = [struct.unpack_from("<2f", d, off + k * 8) for k in range(nverts)]
    off += uv_sets * nverts * 8
    off += 6  # consistencyFlags + additionalData
    ntris, _ntri_pts, has_tris = struct.unpack_from("<HI?", d, off)
    off += 7
    if not has_tris:
        raise ValueError("Expected triangles in NiTriShapeData")
    tris = [struct.unpack_from("<3H", d, off + k * 6) for k in range(ntris)]
    return {
        "verts": verts,
        "norms": norms,
        "tangs": tangs,
        "bitangs": bitangs,
        "uvs": uvs,
        "tris": tris,
    }


def parse_le_skin_bind_and_body_mask(d: bytes) -> tuple[tuple[float, ...], float, dict[int, float]]:
    # NiSkinData header: rot(36) + trans(12) + scale(4) + numBones(4) + hasVertexWeights(1) = 57
    _nbones, has_vw = struct.unpack_from("<IB", d, 52)
    if not has_vw:
        raise ValueError("Source NiSkinData has no vertex weights")
    off = 57
    # Bone 0 is BoneMain (body + head + tail). All 5 bones share the same bind rot/scale.
    brot = struct.unpack_from("<9f", d, off)
    off += 36
    off += 12  # bone translation
    (bsc,) = struct.unpack_from("<f", d, off)
    off += 4
    off += 16  # bone bounding sphere
    (nv,) = struct.unpack_from("<H", d, off)
    off += 2
    body_weights: dict[int, float] = {}
    for k in range(nv):
        vi, w = struct.unpack_from("<Hf", d, off + k * 6)
        body_weights[vi] = w
    return brot, bsc, body_weights


def transform_mesh(mesh: dict, brot: tuple[float, ...], total_scale: float) -> dict:
    verts = []
    norms = []
    tangs = []
    bitangs = []
    for v, n, t, b in zip(mesh["verts"], mesh["norms"], mesh["tangs"], mesh["bitangs"]):
        rv = rot_vec(brot, v)
        verts.append((rv[0] * total_scale, rv[1] * total_scale, rv[2] * total_scale))
        norms.append(normalize3(rot_vec(brot, n)))
        tangs.append(normalize3(rot_vec(brot, t)))
        bitangs.append(normalize3(rot_vec(brot, b)))
    return {
        "verts": verts,
        "norms": norms,
        "tangs": tangs,
        "bitangs": bitangs,
        "uvs": mesh["uvs"],
        "tris": mesh["tris"],
    }


def compute_symmetric_skin_weights(
    verts: list[tuple[float, float, float]],
    body_mask: dict[int, float],
) -> list[list[tuple[int, float]]]:
    """Build smooth symmetric 5-bone weights per vertex.

    Bone indices follow SKIN_BONE_ORDER:
      0 = OwlBody, 1 = OwlWingLInner, 2 = OwlWingLOuter, 3 = OwlWingRInner, 4 = OwlWingROuter.
    """
    per_vert: list[list[tuple[int, float]]] = []
    for i, (x, _y, _z) in enumerate(verts):
        w_body = clamp(body_mask.get(i, 0.0), 0.0, 1.0)
        w_wing = 1.0 - w_body
        entries: list[tuple[int, float]] = []
        if w_wing <= 1e-4:
            entries.append((0, 1.0))
        else:
            if w_body > 1e-4:
                entries.append((0, w_body))
            t_outer = smoothstep((abs(x) - WRIST_BLEND_START) / (WRIST_BLEND_END - WRIST_BLEND_START))
            w_inner = w_wing * (1.0 - t_outer)
            w_outer = w_wing * t_outer
            if x < 0.0:
                inner_idx, outer_idx = 1, 2
            else:
                inner_idx, outer_idx = 3, 4
            if w_inner > 1e-4:
                entries.append((inner_idx, w_inner))
            if w_outer > 1e-4:
                entries.append((outer_idx, w_outer))
        # Sort descending by weight and renormalize to exact 1.0.
        entries.sort(key=lambda pair: -pair[1])
        total = sum(w for _, w in entries)
        entries = [(bi, w / total) for bi, w in entries]
        per_vert.append(entries)
    return per_vert


def pack_bs_trishape_skinned(
    name_idx: int,
    bound: tuple[float, float, float, float],
    skin_idx: int,
    shader_idx: int,
    alpha_idx: int,
) -> bytes:
    identity_rot = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)
    buf = bytearray()
    buf += struct.pack("<iIiI", name_idx, 0, -1, 0x0000000E)  # name, numExtra=0, ctrl=-1, flags
    buf += struct.pack("<3f", 0.0, 0.0, 0.0)
    buf += struct.pack("<9f", *identity_rot)
    buf += struct.pack("<fi", 1.0, -1)  # scale=1, collision=-1
    buf += struct.pack("<4f", *bound)
    buf += struct.pack("<iii", skin_idx, shader_idx, alpha_idx)
    buf += struct.pack("<QHHII", VDESC_SKINNED, 0, 0, 0, 0)  # vdesc, ntris=0, nverts=0, dataSize=0, particleDataSize=0
    assert len(buf) == 120
    return bytes(buf)


def pack_bs_trishape_rigid_vc(
    name_idx: int,
    mesh: dict,
    shader_idx: int,
    alpha_idx: int,
) -> bytes:
    verts = mesh["verts"]
    norms = mesh["norms"]
    tangs = mesh["tangs"]
    bitangs = mesh["bitangs"]
    uvs = mesh["uvs"]
    tris = mesh["tris"]
    nverts = len(verts)
    ntris = len(tris)
    bound = compute_bounding_sphere(verts)
    identity_rot = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)

    vbuf = bytearray(nverts * 32)
    for i in range(nverts):
        vx, vy, vz = verts[i]
        u, v = uvs[i]
        nx, ny, nz = norms[i]
        tx, ty, tz = tangs[i]
        bx, by, bz = bitangs[i]
        struct.pack_into(
            "<4f2e4B4B4B",
            vbuf,
            i * 32,
            vx,
            vy,
            vz,
            bx,
            u,
            v,
            enc_snorm_u8(nx),
            enc_snorm_u8(ny),
            enc_snorm_u8(nz),
            enc_snorm_u8(by),
            enc_snorm_u8(tx),
            enc_snorm_u8(ty),
            enc_snorm_u8(tz),
            enc_snorm_u8(bz),
            255,
            255,
            255,
            255,
        )
    tbuf = bytearray(ntris * 6)
    for i, (i0, i1, i2) in enumerate(tris):
        struct.pack_into("<3H", tbuf, i * 6, i0, i1, i2)

    data_size = len(vbuf) + len(tbuf)
    buf = bytearray()
    buf += struct.pack("<iIiI", name_idx, 0, -1, 0x0000000E)
    buf += struct.pack("<3f", 0.0, 0.0, 0.0)
    buf += struct.pack("<9f", *identity_rot)
    buf += struct.pack("<fi", 1.0, -1)
    buf += struct.pack("<4f", *bound)
    buf += struct.pack("<iii", -1, shader_idx, alpha_idx)
    buf += struct.pack("<QHHI", VDESC_RIGID_VC, ntris, nverts, data_size)
    buf += vbuf
    buf += tbuf
    buf += struct.pack("<I", 0)  # particleDataSize = 0
    return bytes(buf)


def pack_ni_skin_instance(skin_data_idx: int, skin_part_idx: int, skel_root_idx: int, bone_indices: list[int]) -> bytes:
    buf = bytearray()
    buf += struct.pack("<iiiI", skin_data_idx, skin_part_idx, skel_root_idx, len(bone_indices))
    for b in bone_indices:
        buf += struct.pack("<i", b)
    return bytes(buf)


def pack_ni_skin_data(
    verts: list[tuple[float, float, float]],
    per_vert_weights: list[list[tuple[int, float]]],
) -> bytes:
    identity_rot = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)
    nbones = len(SKIN_BONE_ORDER)

    bone_vweights: list[list[tuple[int, float]]] = [[] for _ in range(nbones)]
    for vi, entries in enumerate(per_vert_weights):
        for bi, w in entries:
            bone_vweights[bi].append((vi, w))

    buf = bytearray()
    # Overall skinTransform = Identity (mesh vertices are already in skeletonRoot bind space).
    buf += struct.pack("<9f3ffIB", *identity_rot, 0.0, 0.0, 0.0, 1.0, nbones, 1)

    for b_idx, b_name in enumerate(SKIN_BONE_ORDER):
        wx, wy, wz = BONE_WORLD_POS[b_name]
        # Inverse bind transform = translate(-worldPos), rot=I, scale=1.0
        inv_t = (-wx, -wy, -wz)
        vlist = bone_vweights[b_idx]
        local_pts = [(verts[vi][0] + inv_t[0], verts[vi][1] + inv_t[1], verts[vi][2] + inv_t[2]) for vi, _ in vlist]
        bsphere = compute_bounding_sphere(local_pts)
        buf += struct.pack("<9f3ff4fH", *identity_rot, *inv_t, 1.0, *bsphere, len(vlist))
        for vi, w in vlist:
            buf += struct.pack("<Hf", vi, w)
    return bytes(buf)


def pack_ni_skin_partition(
    mesh: dict,
    per_vert_weights: list[list[tuple[int, float]]],
) -> bytes:
    verts = mesh["verts"]
    norms = mesh["norms"]
    tangs = mesh["tangs"]
    bitangs = mesh["bitangs"]
    uvs = mesh["uvs"]
    tris = mesh["tris"]
    nverts = len(verts)
    ntris = len(tris)
    nbones = len(SKIN_BONE_ORDER)
    vsize = 40
    data_size = nverts * vsize

    # 1. Interleaved SSE vertex buffer (40 B/vert, matching slaughterfish.nif vdesc 0x0005B0007065040A).
    vbuf = bytearray(data_size)
    part_vw = bytearray(nverts * 16)
    part_bi = bytearray(nverts * 4)

    for i in range(nverts):
        vx, vy, vz = verts[i]
        u, v = uvs[i]
        nx, ny, nz = norms[i]
        tx, ty, tz = tangs[i]
        bx, by, bz = bitangs[i]
        entries = per_vert_weights[i]
        w4 = [0.0, 0.0, 0.0, 0.0]
        b4 = [0, 0, 0, 0]
        for k, (bi, w) in enumerate(entries[:4]):
            w4[k] = w
            b4[k] = bi
        struct.pack_into(
            "<4f2e4B4B4e4B",
            vbuf,
            i * vsize,
            vx,
            vy,
            vz,
            bx,
            u,
            v,
            enc_snorm_u8(nx),
            enc_snorm_u8(ny),
            enc_snorm_u8(nz),
            enc_snorm_u8(by),
            enc_snorm_u8(tx),
            enc_snorm_u8(ty),
            enc_snorm_u8(tz),
            enc_snorm_u8(bz),
            w4[0],
            w4[1],
            w4[2],
            w4[3],
            b4[0],
            b4[1],
            b4[2],
            b4[3],
        )
        struct.pack_into("<4f", part_vw, i * 16, w4[0], w4[1], w4[2], w4[3])
        struct.pack_into("<4B", part_bi, i * 4, b4[0], b4[1], b4[2], b4[3])

    tbuf = bytearray(ntris * 6)
    for i, (i0, i1, i2) in enumerate(tris):
        struct.pack_into("<3H", tbuf, i * 6, i0, i1, i2)

    buf = bytearray()
    buf += struct.pack("<IIIQ", 1, data_size, vsize, VDESC_SKINNED)
    buf += vbuf
    # Partition[0]
    buf += struct.pack("<5H", nverts, ntris, nbones, 0, 4)
    buf += struct.pack(f"<{nbones}H", *range(nbones))
    buf += struct.pack("<B", 1)  # hasVertexMap = 1
    buf += struct.pack(f"<{nverts}H", *range(nverts))
    buf += struct.pack("<B", 1)  # hasVertexWeights = 1
    buf += part_vw
    # stripLengths empty (numStrips == 0)
    buf += struct.pack("<B", 1)  # hasFaces = 1
    buf += tbuf
    buf += struct.pack("<B", 1)  # hasBoneIndices = 1
    buf += part_bi
    buf += struct.pack("<HQ", 0, VDESC_SKINNED)  # unkShort = 0, vertexDesc
    buf += tbuf  # trueTriangles
    return bytes(buf)


def pack_bs_lighting_shader(
    sf1: int,
    sf2: int,
    texset_idx: int,
    emissive_color: tuple[float, float, float],
    emissive_mult: float,
    glossiness: float,
    spec_color: tuple[float, float, float],
    spec_strength: float,
) -> bytes:
    # 100-byte Default (shaderType=0) BSLightingShaderProperty, matching FirebirdHawk.nif.
    buf = bytearray()
    buf += struct.pack("<IiIiII", 0, -1, 0, -1, sf1, sf2)  # shaderType=0, name=-1, numExtra=0, ctrl=-1, sf1, sf2
    buf += struct.pack("<4f", 0.0, 0.0, 1.0, 1.0)  # uvOffset, uvScale
    buf += struct.pack("<i", texset_idx)
    buf += struct.pack("<3f", *emissive_color)
    buf += struct.pack("<fIfff", emissive_mult, 3, 1.0, 0.0, glossiness)  # clamp=WRAP_S_WRAP_T(3), alpha=1, refr=0
    buf += struct.pack("<3f", *spec_color)
    buf += struct.pack("<3f", spec_strength, 0.3, 2.0)  # lightingEffect1, lightingEffect2
    assert len(buf) == 100
    return bytes(buf)


def pack_texture_set(paths: list[str]) -> bytes:
    # Skyrim BSShaderTextureSet always has 9 slots.
    slots = (paths + [""] * 9)[:9]
    buf = bytearray(struct.pack("<I", 9))
    for s in slots:
        sb = s.encode("latin1")
        buf += struct.pack("<I", len(sb)) + sb
    return bytes(buf)


def pack_ni_alpha_property(flags: int = 0x12EC, threshold: int = 128) -> bytes:
    return struct.pack("<iIiHB", -1, 0, -1, flags, threshold)


def pack_bs_value_node(
    name_idx: int,
    pos: tuple[float, float, float],
    rot: tuple[float, ...],
    value: int,
    value_flags: int = 0x00,
    flags: int = 0x0008000E,
) -> bytes:
    # Exact 85-byte SSE BSValueNode layout verified against Skyrim - Meshes1.bsa
    # (meshes\magic\iceprojectile01.nif blocks 57/58 and icehazard01.nif block 2).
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


def build_owl_nif(src_nif_path: Path = DEFAULT_SRC_NIF) -> bytes:
    src = parse_nif(src_nif_path.read_bytes())
    brot, bsc, body_mask = parse_le_skin_bind_and_body_mask(src["blocks"][10][1])
    total_scale = bsc * OWL_SCALE

    body_mesh = transform_mesh(parse_le_trishape_data(src["blocks"][8][1]), brot, total_scale)
    eyes_mesh = transform_mesh(parse_le_trishape_data(src["blocks"][16][1]), brot, total_scale)
    per_vert_weights = compute_symmetric_skin_weights(body_mesh["verts"], body_mask)

    strings: list[str] = []
    str_to_idx: dict[str, int] = {}

    def intern(text: str) -> int:
        if text not in str_to_idx:
            str_to_idx[text] = len(strings)
            strings.append(text)
        return str_to_idx[text]

    identity_rot = (1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0)

    # Exact vanilla IceProjectile01.nif rotations for trailing frost AddOnNodes:
    #   AddOnNode15 -> MPS\MPSFrostMistTrail01.nif  (swirling cold mist + drifting sparks)
    #   AddOnNode18 -> MPS\MPSFrostMAGIceSpray.nif  (fine icy frost spray + sparkles)
    addon15_rot = (1.0, 0.0, 0.0, 0.0, 0.0, -1.0, 0.0, 1.0, 0.0)
    addon18_rot = (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, -1.0, 0.0)

    # Fixed block layout (18 blocks total):
    #  0: BSFadeNode "FrostOwl"  (extras=[1], children=[2, 7, 16, 17])
    #  1: BSXFlags ("BSX", 0x0011 = kAnimated | kAddon, matching vanilla IceProjectile01.nif)
    #  2: NiNode "OwlBody"       (children=[3, 5, 14])
    #  3: NiNode "OwlWingLInner" (children=[4])
    #  4: NiNode "OwlWingLOuter" (children=[])
    #  5: NiNode "OwlWingRInner" (children=[6])
    #  6: NiNode "OwlWingROuter" (children=[])
    #  7: BSTriShape "FrostOwlBody" (skinned: skin=8, shader=11, alpha=13)
    #  8: NiSkinInstance (data=9, part=10, skelRoot=0, bones=[2, 3, 4, 5, 6])
    #  9: NiSkinData
    # 10: NiSkinPartition
    # 11: BSLightingShaderProperty (body: kSkinned | kSpecular | kOwnEmit | kTwoSided | kZBufferTest/Write)
    # 12: BSShaderTextureSet (shared: FrostOwl.dds + FrostOwl_n.dds)
    # 13: NiAlphaProperty (alpha test cutout for feathers)
    # 14: BSTriShape "FrostOwlEyes" (rigid under OwlBody: shader=15, alpha=-1)
    # 15: BSLightingShaderProperty (glowing ice-cyan eyes)
    # 16: BSValueNode "AddOnNode15" (ADDN 15 = MPSFrostMistTrail01, swirling cold vapor trail)
    # 17: BSValueNode "AddOnNode18" (ADDN 18 = MPSFrostMAGIceSpray, fine icy frost spray)
    blocks: list[tuple[str, bytes]] = [
        (
            "BSFadeNode",
            pack_node_block(
                name_idx=intern("FrostOwl"),
                extras=[1],
                flags=0x000E,
                pos=(0.0, 0.0, 0.0),
                rot=identity_rot,
                scale=1.0,
                children=[2, 7, 16, 17],
            ),
        ),
        ("BSXFlags", struct.pack("<iI", intern("BSX"), 0x00000011)),
        (
            "NiNode",
            pack_node_block(
                name_idx=intern(BONE_BODY),
                extras=[],
                flags=0x000E,
                pos=BONE_LOCAL_POS[BONE_BODY],
                rot=identity_rot,
                scale=1.0,
                children=[3, 5, 14],
            ),
        ),
        (
            "NiNode",
            pack_node_block(
                name_idx=intern(BONE_L_INNER),
                extras=[],
                flags=0x000E,
                pos=BONE_LOCAL_POS[BONE_L_INNER],
                rot=identity_rot,
                scale=1.0,
                children=[4],
            ),
        ),
        (
            "NiNode",
            pack_node_block(
                name_idx=intern(BONE_L_OUTER),
                extras=[],
                flags=0x000E,
                pos=BONE_LOCAL_POS[BONE_L_OUTER],
                rot=identity_rot,
                scale=1.0,
                children=[],
            ),
        ),
        (
            "NiNode",
            pack_node_block(
                name_idx=intern(BONE_R_INNER),
                extras=[],
                flags=0x000E,
                pos=BONE_LOCAL_POS[BONE_R_INNER],
                rot=identity_rot,
                scale=1.0,
                children=[6],
            ),
        ),
        (
            "NiNode",
            pack_node_block(
                name_idx=intern(BONE_R_OUTER),
                extras=[],
                flags=0x000E,
                pos=BONE_LOCAL_POS[BONE_R_OUTER],
                rot=identity_rot,
                scale=1.0,
                children=[],
            ),
        ),
        (
            "BSTriShape",
            pack_bs_trishape_skinned(
                name_idx=intern("FrostOwlBody"),
                bound=compute_bounding_sphere(body_mesh["verts"]),
                skin_idx=8,
                shader_idx=11,
                alpha_idx=13,
            ),
        ),
        ("NiSkinInstance", pack_ni_skin_instance(skin_data_idx=9, skin_part_idx=10, skel_root_idx=0, bone_indices=[2, 3, 4, 5, 6])),
        ("NiSkinData", pack_ni_skin_data(body_mesh["verts"], per_vert_weights)),
        ("NiSkinPartition", pack_ni_skin_partition(body_mesh, per_vert_weights)),
        (
            "BSLightingShaderProperty",
            pack_bs_lighting_shader(
                sf1=0x82400303,  # ZBufferTest | Remappable | OwnEmit | CastShadows | ReceiveShadows | Skinned | Specular
                sf2=0x00000011,  # TwoSided | ZBufferWrite
                texset_idx=12,
                emissive_color=(0.30, 0.78, 1.00),
                emissive_mult=0.70,
                glossiness=90.0,
                spec_color=(0.70, 0.92, 1.00),
                spec_strength=1.40,
            ),
        ),
        ("BSShaderTextureSet", pack_texture_set([TEX_DIFFUSE_PATH, TEX_NORMAL_PATH])),
        ("NiAlphaProperty", pack_ni_alpha_property(flags=0x12EC, threshold=128)),
        (
            "BSTriShape",
            pack_bs_trishape_rigid_vc(
                name_idx=intern("FrostOwlEyes"),
                mesh=eyes_mesh,
                shader_idx=15,
                alpha_idx=-1,
            ),
        ),
        (
            "BSLightingShaderProperty",
            pack_bs_lighting_shader(
                sf1=0x82400301,  # ZBufferTest | Remappable | OwnEmit | CastShadows | ReceiveShadows | Specular (rigid)
                sf2=0x00000021,  # VertexColors | ZBufferWrite
                texset_idx=12,
                emissive_color=(0.45, 0.94, 1.00),
                emissive_mult=2.40,
                glossiness=160.0,
                spec_color=(0.80, 0.96, 1.00),
                spec_strength=2.00,
            ),
        ),
        (
            "BSValueNode",
            pack_bs_value_node(
                name_idx=intern("AddOnNode15"),
                pos=(0.0, -6.0, 0.0),
                rot=addon15_rot,
                value=15,
            ),
        ),
        (
            "BSValueNode",
            pack_bs_value_node(
                name_idx=intern("AddOnNode18"),
                pos=(0.0, -12.0, 0.0),
                rot=addon18_rot,
                value=18,
            ),
        ),
    ]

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
    for m in ("Firebird", "BuildOwlNif.py", ""):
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


def _frost_tint_rgb565(c: int) -> int:
    r = ((c >> 11) & 0x1F) / 31.0
    g = ((c >> 5) & 0x3F) / 63.0
    b = (c & 0x1F) / 31.0
    lum = 0.299 * r + 0.587 * g + 0.114 * b
    r_ice = clamp(0.10 + 0.84 * (lum ** 1.05), 0.0, 1.0)
    g_ice = clamp(0.32 + 0.66 * (lum ** 0.85), 0.0, 1.0)
    b_ice = clamp(0.55 + 0.45 * (lum ** 0.72), 0.0, 1.0)
    return (int(round(r_ice * 31.0)) << 11) | (int(round(g_ice * 63.0)) << 5) | int(round(b_ice * 31.0))


def _dxt5_mip_bytes(width: int, height: int) -> int:
    return max(1, (width + 3) // 4) * max(1, (height + 3) // 4) * 16


def build_dds_1024_dxt5(src_path: Path, frost_tint: bool) -> bytes:
    raw = src_path.read_bytes()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        raise ValueError(f"Invalid DDS header in {src_path}")
    height, width, _pitch, _depth, mips = struct.unpack_from("<5I", raw, 12)
    fourcc = raw[84:88]
    if fourcc != b"DXT5":
        raise ValueError(f"Expected DXT5 DDS in {src_path}, got {fourcc!r}")
    if width < 1024 or height < 1024 or width != height:
        raise ValueError(f"Expected square >=1024 texture in {src_path}, got {width}x{height}")

    skip_bytes = 0
    w, h, rem_mips = width, height, mips
    while w > 1024:
        skip_bytes += _dxt5_mip_bytes(w, h)
        w //= 2
        h //= 2
        rem_mips -= 1

    header = bytearray(raw[:128])
    struct.pack_into("<I", header, 12, h)
    struct.pack_into("<I", header, 16, w)
    struct.pack_into("<I", header, 20, _dxt5_mip_bytes(w, h))
    struct.pack_into("<I", header, 28, rem_mips)

    body = bytearray(raw[128 + skip_bytes :])
    if frost_tint:
        # Build 65536-entry RGB565 LUT for instantaneous deterministic frost re-tinting.
        lut = [_frost_tint_rgb565(c) for c in range(65536)]
        for off in range(0, len(body), 16):
            c0, c1 = struct.unpack_from("<HH", body, off + 8)
            struct.pack_into("<HH", body, off + 8, lut[c0], lut[c1])

    return bytes(header) + bytes(body)


def verify_owl_nif_blob(blob: bytes) -> list[str]:
    errors: list[str] = []
    try:
        parsed = parse_nif(blob)
    except Exception as exc:
        return [f"Failed to parse FrostOwl.nif: {exc}"]

    if parsed["user_ver"] != 12 or parsed["user_ver2"] != 100:
        errors.append(f"Expected SSE NIF user=12/user2=100, got {parsed['user_ver']}/{parsed['user_ver2']}")

    types = [t for t, _ in parsed["blocks"]]
    for forbidden in ("NiPathInterpolator", "NiTransformController", "NiTriShape", "bhkCollisionObject"):
        if forbidden in types:
            errors.append(f"Forbidden block type present in FrostOwl.nif: {forbidden}")

    if types.count("BSTriShape") != 2:
        errors.append(f"Expected 2 BSTriShape blocks in FrostOwl.nif, found {types.count('BSTriShape')}")
    if types.count("NiSkinInstance") != 1 or types.count("NiSkinPartition") != 1:
        errors.append("FrostOwl.nif must contain 1 NiSkinInstance and 1 NiSkinPartition")
    if types.count("BSValueNode") != 2:
        errors.append(f"Expected 2 BSValueNode frost trail emitters in FrostOwl.nif, found {types.count('BSValueNode')}")
    for btype, bdata in parsed["blocks"]:
        if btype == "BSXFlags":
            bsx = struct.unpack_from("<I", bdata, 4)[0]
            if (bsx & 0x00000011) != 0x00000011:
                errors.append(f"FrostOwl.nif BSXFlags missing kAnimated|kAddon (0x11): got 0x{bsx:08X}")

    strings = set(parsed["strings"])
    for req in REQUIRED_NODES:
        if req not in strings:
            errors.append(f"Missing required node string '{req}' in FrostOwl.nif")
    if "EditorMarker" in strings:
        errors.append("EditorMarker must not be present in FrostOwl.nif")

    # Verify standalone texture paths (must NOT reference external mihailowl textures).
    tex_paths: list[str] = []
    for btype, bdata in parsed["blocks"]:
        if btype == "BSShaderTextureSet":
            (ntex,) = struct.unpack_from("<I", bdata, 0)
            off = 4
            for _ in range(ntex):
                (ln,) = struct.unpack_from("<I", bdata, off)
                off += 4
                s = bdata[off : off + ln].decode("latin1")
                off += ln
                if s:
                    tex_paths.append(s)
    if TEX_DIFFUSE_PATH not in tex_paths or TEX_NORMAL_PATH not in tex_paths:
        errors.append(f"FrostOwl.nif textures mismatch: {tex_paths}")
    for tp in tex_paths:
        if "mihail" in tp.lower():
            errors.append(f"FrostOwl.nif references external texture path: {tp}")

    if parsed["footer"] != struct.pack("<Ii", 1, 0):
        errors.append(f"Unexpected NIF footer in FrostOwl.nif: {parsed['footer'].hex()}")
    return errors


def verify_dds_file(path: Path) -> list[str]:
    if not path.is_file():
        return [f"Missing texture file: {path.relative_to(ROOT).as_posix()}"]
    raw = path.read_bytes()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        return [f"Invalid DDS header in {path.name}"]
    h, w, _pitch, _depth, mips = struct.unpack_from("<5I", raw, 12)
    fourcc = raw[84:88]
    if w != 1024 or h != 1024 or fourcc != b"DXT5" or mips < 10:
        return [f"Unexpected DDS format in {path.name}: {w}x{h} fourcc={fourcc!r} mips={mips}"]
    return []


def main() -> int:
    parser = argparse.ArgumentParser(description="Build deterministic SSE FrostOwl.nif and frost-tinted DDS textures.")
    parser.add_argument("--src-nif", type=Path, default=DEFAULT_SRC_NIF)
    parser.add_argument("--src-diffuse", type=Path, default=DEFAULT_SRC_DIFFUSE)
    parser.add_argument("--src-normal", type=Path, default=DEFAULT_SRC_NORMAL)
    parser.add_argument("--out-nif", type=Path, default=DEFAULT_OUT_NIF)
    parser.add_argument("--out-diffuse", type=Path, default=DEFAULT_OUT_DIFFUSE)
    parser.add_argument("--out-normal", type=Path, default=DEFAULT_OUT_NORMAL)
    parser.add_argument("--check", action="store_true", help="Verify FrostOwl.nif and textures structure/sync")
    args = parser.parse_args()

    if args.check:
        errs: list[str] = []
        if not args.out_nif.is_file():
            errs.append(f"Missing {args.out_nif}")
        else:
            actual_nif = args.out_nif.read_bytes()
            errs.extend(verify_owl_nif_blob(actual_nif))
            if args.src_nif.is_file():
                expected_nif = build_owl_nif(args.src_nif)
                if actual_nif != expected_nif:
                    errs.append(
                        f"{args.out_nif} is out of sync with tools/BuildOwlNif.py "
                        f"({len(actual_nif)} vs {len(expected_nif)} bytes)"
                    )
        errs.extend(verify_dds_file(args.out_diffuse))
        errs.extend(verify_dds_file(args.out_normal))
        if errs:
            for e in errs:
                print(f"[FAIL] {e}", file=sys.stderr)
            return 1
        print(f"[OK] {args.out_nif} ({args.out_nif.stat().st_size} bytes, SSE user2=100, skinned BSTriShape + glowing eyes + 1024 DXT5 textures)")
        return 0

    nif_blob = build_owl_nif(args.src_nif)
    errs = verify_owl_nif_blob(nif_blob)
    if errs:
        for e in errs:
            print(f"[FAIL] {e}", file=sys.stderr)
        return 1
    args.out_nif.parent.mkdir(parents=True, exist_ok=True)
    args.out_nif.write_bytes(nif_blob)

    diff_blob = build_dds_1024_dxt5(args.src_diffuse, frost_tint=True)
    norm_blob = build_dds_1024_dxt5(args.src_normal, frost_tint=False)
    args.out_diffuse.parent.mkdir(parents=True, exist_ok=True)
    args.out_diffuse.write_bytes(diff_blob)
    args.out_normal.write_bytes(norm_blob)

    print(
        f"Generated {args.out_nif} ({len(nif_blob)} B), "
        f"{args.out_diffuse} ({len(diff_blob)} B), "
        f"{args.out_normal} ({len(norm_blob)} B)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
