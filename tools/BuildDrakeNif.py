#!/usr/bin/env python3
"""Build Ember Drake's original rigid, faceted SSE projectile mesh."""

from __future__ import annotations

import argparse
import math
import struct
from pathlib import Path

from BuildHawkNif import IDENTITY_ROT, MESH_OUT_DIR, pack_av_object, pack_bs_value_node, pack_node_block, pack_sse_nif, parse_nif

Vec3 = tuple[float, float, float]
Color = tuple[int, int, int]
Triangle = tuple[tuple[Vec3, Color], tuple[Vec3, Color], tuple[Vec3, Color]]
Mesh = list[Triangle]

OUTPUT = MESH_OUT_DIR / "EmberDrake.nif"
ROOT_NODE = "EmberDrake"
BODY_NODE = "DrakeBody"
WING_NODES = ("DrakeWingL", "DrakeWingTipL", "DrakeWingR", "DrakeWingTipR")
TAIL_NODES = ("DrakeTail", "DrakeTailTip")
SPARK_NODE = "AddOnNode05"  # MPSFireBallSparkTrail, from Skyrim.esm and FireballProjectile01.nif
MATERIAL_TEXTURES = (r"textures\white.dds", r"textures\default_n.dds")
VERTEX_DESC = 0x3B00007650408  # 32-byte SSE position, UV, normal, tangent and color
VERTEX = struct.Struct("<4f2e12B")
ZERO = (0.0, 0.0, 0.0)

SKIN = (93, 26, 19)
SHADOW = (48, 15, 17)
SCALE_EDGE = (151, 48, 23)
BELLY = (194, 80, 29)
HORN = (236, 145, 75)
MEMBRANE = (222, 63, 24)
MEMBRANE_EDGE = (116, 22, 16)
GLOW = (255, 194, 69)


def subtract(a: Vec3, b: Vec3) -> Vec3:
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a: Vec3, b: Vec3) -> Vec3:
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(v: Vec3) -> Vec3:
    length = math.hypot(*v)
    return (v[0] / length, v[1] / length, v[2] / length)


def face(mesh: Mesh, a: Vec3, b: Vec3, c: Vec3, color: Color) -> None:
    mesh.append(((a, color), (b, color), (c, color)))


def shell(mesh: Mesh, rings: list[list[Vec3]], band_colors: tuple[Color, ...], cap_color: Color) -> None:
    for front, back in zip(rings, rings[1:]):
        for i, color in enumerate(band_colors):
            j = (i + 1) % len(front)
            face(mesh, front[i], back[i], front[j], color)
            face(mesh, front[j], back[i], back[j], color)
    for i in range(1, len(rings[0]) - 1):
        face(mesh, rings[0][0], rings[0][i], rings[0][i + 1], cap_color)
        face(mesh, rings[-1][0], rings[-1][i + 1], rings[-1][i], cap_color)


def loft(mesh: Mesh, sections: list[tuple[float, float, float, float]], colors: tuple[Color, ...]) -> None:
    angles = [math.tau * i / len(colors) for i in range(len(colors))]
    rings = [[(width * math.cos(a), y, z + height * math.sin(a)) for a in angles]
             for y, z, width, height in sections]
    shell(mesh, rings, colors, colors[0])


def tube(mesh: Mesh, start: Vec3, end: Vec3, base: float, tip: float, color: Color) -> None:
    axis = unit(subtract(end, start))
    reference = (0.0, 0.0, 1.0) if abs(axis[2]) < 0.9 else (0.0, 1.0, 0.0)
    u = unit(cross(axis, reference))
    v = cross(u, axis)
    angles = [math.tau * i / 5 for i in range(5)]
    rings = [[tuple(center[j] + radius * (u[j] * math.cos(a) + v[j] * math.sin(a)) for j in range(3))
              for a in angles] for center, radius in ((start, base), (end, tip))]
    shell(mesh, rings, (color,) * 5, color)


def body_mesh() -> tuple[Mesh, Mesh]:
    body: Mesh = []
    glow: Mesh = []
    bands = (SKIN, SCALE_EDGE, SKIN, SKIN, SHADOW, BELLY, BELLY, SHADOW)
    loft(body, [(-19, -1, 3.2, 3.4), (-11, -0.5, 6.7, 5.8), (1, 0, 9.3, 7.5),
                (11, 2, 8.1, 7.0), (18, 5, 4.7, 4.6), (24, 8, 3.9, 3.7)], bands)
    loft(body, [(19, 9.2, 3.7, 4.3), (23, 10.1, 5.6, 4.9), (28, 9.1, 4.8, 3.3),
                (36, 7.9, 2.8, 2.4), (38, 7.9, 2.0, 1.5)], bands)
    loft(body, [(23, 6.1, 4.0, 1.9), (29, 4.4, 3.9, 1.3), (37, 5.5, 2.3, 0.7)],
         (SHADOW, SHADOW, SHADOW, BELLY, BELLY, BELLY))
    for side in (-1, 1):
        def at(x: float, y: float, z: float) -> Vec3:
            return (side * x, y, z)

        tube(body, at(3.2, 22, 12.5), at(8.7, 13, 21), 1.8, 0.17, HORN)
        tube(body, at(4.5, 23, 9.1), at(10, 17, 12.5), 1.35, 0.12, SCALE_EDGE)
        tube(glow, at(4.45, 28, 10.1), at(5.65, 26.1, 10.8), 0.9, 0.58, GLOW)
        for y in (28, 32, 35):
            tube(body, at(2.4, y, 7.0), at(2.4, y + 0.5, 5.5), 0.52, 0.12, HORN)
        for y, width in ((9, 6.4), (-10, 5.1)):
            tube(body, at(width, y, -2.6), at(width + 2.7, y - 5, -8), 2.1, 1.25, SKIN)
            tube(body, at(width + 2.7, y - 5, -8), at(width + 1.0, y - 9, -6.5), 1.24, 0.72, SHADOW)
            tube(body, at(width + 1.0, y - 9, -6.5), at(width + 0.2, y - 11, -7.3), 0.65, 0.12, HORN)
        tube(glow, at(2.3, 10, -3.2), at(1.7, 19, 1.3), 1.20, 0.62, GLOW)
    for y, z, height in ((-15, 3, 4), (-9, 5.3, 5), (0, 7, 5.8), (8, 7.9, 5.0), (15, 8, 3.5)):
        tube(body, (0, y, z), (0, y - 3, z + height), 1.55, 0.15, SCALE_EDGE)
    # Stretch the neck between the shoulders and skull. Apply the same mapping
    # to the jaw, eyes, horns and teeth so the head stays assembled.
    def extend_neck(mesh: Mesh) -> Mesh:
        return [tuple(((x, y + max(0.0, min(9.0, (y - 12) * 0.85)), z), color)
                      for (x, y, z), color in triangle) for triangle in mesh]

    return extend_neck(body), extend_neck(glow)


def wing_mesh(outer: bool, side: int) -> Mesh:
    # Both segments meet on x=19, z=1 in shoulder coordinates, the elbow's local Y axis.
    if outer:
        border = [(0, 0, 0), (12, -3, 0), (28, -6, -1), (40, -21, -3), (25, -17, -2),
                  (19, -32, -5), (10, -23, -3), (5, -28, -3), (0, -24, 0)]
        center = (8.5, -12, 0.5)
        fingers = (3, 5, 7)
    else:
        border = [(0, 0, 0), (8, 5, 2.4), (19, 3, 1), (19, -21, 1), (14, -18, -1.7),
                  (9, -24, -3), (6, -18.5, -3), (0, -18, -2.5)]
        center = (9, -9, 0.8)
        fingers = (5,)
    mesh: Mesh = []
    for i, point in enumerate(border):
        following = border[(i + 1) % len(border)]
        mesh.append(((center, MEMBRANE), (following, MEMBRANE_EDGE), (point, MEMBRANE_EDGE)))
    for i in range(2):
        tube(mesh, border[i], border[i + 1], 1.35 - i * 0.37, 0.85 - i * 0.33, SKIN)
    for index in fingers:
        tube(mesh, (0, 0, 0), border[index], 0.68, 0.17, SCALE_EDGE)
    if outer:
        tube(mesh, border[2], border[3], 0.52, 0.12, SCALE_EDGE)
    if side < 0:
        mesh = [tuple(((-p[0], p[1], p[2]), color) for p, color in reversed(tri)) for tri in mesh]
    return mesh


def tail_mesh(tip: bool) -> Mesh:
    mesh: Mesh = []
    sections = [(-27, -2.5, 0.22, 0.32), (-18, -2, 1.05, 0.7), (-8, -1.1, 1.52, 1.26),
                (1, 0, 2.15, 1.7)] if tip else [
        (-22, -1, 2.05, 1.6), (-13, -2.0, 2.6, 2.3), (-5, -1, 3.2, 2.5), (2, 0, 3.7, 3.1)
    ]
    loft(mesh, sections, (SKIN, SCALE_EDGE, SKIN, SHADOW, BELLY, SHADOW))
    for y, z, height in ((-18, -1, 2.5), (-9, 0.5, 3.4)):
        tube(mesh, (0, y, z), (0, y - 3, z + height), 0.84, 0.12, SCALE_EDGE)
    if tip:
        tube(mesh, (0, -20.0, -1.9), (0, -29.0, -0.1), 1.30, 0.12, HORN)
    return mesh


def pack_mesh(name: int, shader: int, mesh: Mesh) -> bytes:
    positions = [position for triangle in mesh for position, _ in triangle]
    center = tuple((min(p[i] for p in positions) + max(p[i] for p in positions)) / 2 for i in range(3))
    radius = max(math.dist(center, p) for p in positions)
    vertices = bytearray()

    def norm_byte(component: float) -> int:
        return min(255, max(0, round((component + 1.0) * 127.5)))

    for triangle in mesh:
        a, b, c = (position for position, _ in triangle)
        edge = subtract(b, a)
        normal = unit(cross(edge, subtract(c, a)))
        tangent = unit(edge)
        bitangent = cross(normal, tangent)
        vectors = tuple(norm_byte(component) for component in (*normal, bitangent[1], *tangent, bitangent[2]))
        for position, color in triangle:
            vertices.extend(VERTEX.pack(*position, bitangent[0], 0.5, 0.5, *vectors, *color, 255))
    indices = struct.pack(f"<{len(positions)}H", *range(len(positions)))
    return (
        pack_av_object(name, [], 0x000E, ZERO, IDENTITY_ROT, 1.0)
        + struct.pack("<4fiiiQHHI", *center, radius, -1, shader, -1, VERTEX_DESC,
                      len(mesh), len(positions), len(vertices) + len(indices))
        + vertices + indices + struct.pack("<I", 0)
    )


def pack_shader(textures: int, emission: tuple[float, float, float, float], two_sided: bool) -> bytes:
    # Default lighting shader, OwnEmit + ZBufferTest, ZBufferWrite + VertexColors.
    flags1 = 0x80400301
    flags2 = 0x21 | (0x10 if two_sided else 0)
    return struct.pack(
        "<IiIiII4fi4fI9f",
        0, -1, 0, -1, flags1, flags2, 0.0, 0.0, 1.0, 1.0, textures, *emission,
        3, 1.0, 0.0, 18.0, 0.60, 0.32, 0.21, 0.30, 0.30, 2.0,
    )


def build_drake_nif() -> bytes:
    strings: list[str] = []
    blocks: list[tuple[str, bytes]] = [("BSFadeNode", b"")]

    def name_index(name: str) -> int:
        strings.append(name)
        return len(strings) - 1

    def add(block_type: str, data: bytes) -> int:
        blocks.append((block_type, data))
        return len(blocks) - 1

    def node(name: str, position: Vec3, children: list[int]) -> int:
        return add("NiNode", pack_node_block(name_index(name), [], 0x000E, position, IDENTITY_ROT, 1.0, children))

    texture_paths = MATERIAL_TEXTURES + ("",) * 7
    textures = add("BSShaderTextureSet", struct.pack("<I", len(texture_paths)) + b"".join(
        struct.pack("<I", len(path)) + path.encode("ascii") for path in texture_paths
    ))

    def shape(name: str, mesh: Mesh, emission: tuple[float, float, float, float], two_sided: bool = False) -> int:
        shader = add("BSLightingShaderProperty", pack_shader(textures, emission, two_sided))
        return add("BSTriShape", pack_mesh(name_index(name), shader, mesh))

    coal = (0.38, 0.072, 0.012, 0.56)
    hot = (1.0, 0.27, 0.037, 1.8)
    wings = (0.65, 0.10, 0.018, 0.84)
    body, glow = body_mesh()
    body_children = [shape("FacetedScales", body, coal), shape("EmberEyesAndThroat", glow, hot)]
    left_inner, left_outer, right_inner, right_outer = WING_NODES
    for side, shoulder_name, elbow_name in ((-1, left_inner, left_outer), (1, right_inner, right_outer)):
        elbow = node(elbow_name, (19 * side, 3, 1), [
            shape(f"{elbow_name}Membrane", wing_mesh(True, side), wings, two_sided=True)
        ])
        body_children.append(node(shoulder_name, (7 * side, 6, 3), [
            shape(f"{shoulder_name}Membrane", wing_mesh(False, side), wings, two_sided=True), elbow
        ]))
    tail_tip = node(TAIL_NODES[1], (0, -22, -1), [shape("TailTipScales", tail_mesh(True), coal)])
    body_children.append(node(TAIL_NODES[0], (0, -16, -0.7), [
        shape("TailScales", tail_mesh(False), coal), tail_tip
    ]))

    body_node = node(BODY_NODE, ZERO, body_children)
    spark = add("BSValueNode", pack_bs_value_node(name_index(SPARK_NODE), (0, -17, 0), IDENTITY_ROT, 5))
    bsx = add("BSXFlags", struct.pack("<iI", name_index("BSX"), 0x11))
    blocks[0] = ("BSFadeNode", pack_node_block(
        name_index(ROOT_NODE), [bsx], 0x000E, ZERO, IDENTITY_ROT, 1.0, [body_node, spark]
    ))
    return pack_sse_nif(blocks, strings, "BuildDrakeNif.py")


def verify_drake_nif(blob: bytes) -> None:
    nif = parse_nif(blob)
    if (nif["user_ver"], nif["user_ver2"], nif["footer"]) != (12, 100, struct.pack("<Ii", 1, 0)):
        raise ValueError("Expected an SSE NIF with a single root")
    if nif["blocks"][0][0] != "BSFadeNode":
        raise ValueError("Ember Drake's root must be a BSFadeNode")
    node_names = {nif["strings"][struct.unpack_from("<i", data)[0]]
                  for tag, data in nif["blocks"] if tag in ("BSFadeNode", "NiNode", "BSValueNode")}
    if node_names != {ROOT_NODE, BODY_NODE, SPARK_NODE, *WING_NODES, *TAIL_NODES}:
        raise ValueError("Ember Drake's animation nodes do not match the model")
    shapes = [data for tag, data in nif["blocks"] if tag == "BSTriShape"]
    if len(shapes) != 8:
        raise ValueError("Expected eight rigid Ember Drake meshes")
    for data in shapes:
        skin, shader, alpha, desc, triangles, vertices, size = struct.unpack_from("<iiiQHHI", data, 88)
        if (skin, alpha, desc) != (-1, -1, VERTEX_DESC) or not 0 <= shader < len(nif["blocks"]):
            raise ValueError("Ember Drake requires rigid SSE meshes with a lighting shader")
        if nif["blocks"][shader][0] != "BSLightingShaderProperty":
            raise ValueError("Ember Drake's mesh must reference a BSLightingShaderProperty")
        if not triangles or vertices != 3 * triangles or size != vertices * VERTEX.size + 6 * triangles:
            raise ValueError("Invalid Ember Drake mesh size")
        if len(data) != 116 + size + 4 or data[-4:] != bytes(4):
            raise ValueError("Unexpected SSE particle data in Ember Drake mesh")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify the committed mesh")
    parser.add_argument("--out", type=Path, default=OUTPUT)
    args = parser.parse_args()
    blob = build_drake_nif()
    verify_drake_nif(blob)
    if args.check:
        if not args.out.is_file() or args.out.read_bytes() != blob:
            parser.exit(1, f"{args.out} is out of sync with BuildDrakeNif.py\n")
        print(f"[OK] {args.out} ({len(blob)} bytes, eight rigid SSE meshes)")
    else:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(blob)
        print(f"Generated {args.out} ({len(blob)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
