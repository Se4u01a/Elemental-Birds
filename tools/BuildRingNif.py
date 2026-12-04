"""Generate the asymmetric three-tooth ring used by the standalone spell example."""
import math
from pathlib import Path
import struct

from BuildDrakeNif import pack_mesh, pack_shader, MATERIAL_TEXTURES, ZERO
from BuildHawkNif import pack_node_block, pack_sse_nif, IDENTITY_ROT


def build():
    mesh = []
    sections = []
    for i in range(36):
        angle = math.tau * i / 36
        outer = 20 if i % 12 == 0 else 15
        sections.append([(r * math.cos(angle), r * math.sin(angle), z)
                         for r, z in ((10, 0), (12, 2), (outer, 0), (12, -2))])
    for i, section in enumerate(sections):
        nxt = sections[(i + 1) % len(sections)]
        color = (255, 171, 49) if i % 12 < 3 else (133, 63, 24)
        for j in range(4):
            k = (j + 1) % 4
            for tri in ((section[j], section[k], nxt[j]), (section[k], nxt[k], nxt[j])):
                mesh.append(tuple((p, color) for p in tri))
    strings = ["ArcRing", "RingPivot", "RingRotor", "Ring"]
    paths = MATERIAL_TEXTURES + ("",) * 7
    textures = struct.pack("<I", len(paths)) + b"".join(struct.pack("<I", len(s)) + s.encode() for s in paths)
    blocks = [(kind, pack_node_block(i, [], 0x000e, ZERO, IDENTITY_ROT, 1, [i + 1]))
              for i, kind in enumerate(("BSFadeNode", "NiNode", "NiNode"))]
    blocks.extend([("BSTriShape", pack_mesh(3, 4, mesh)),
                   ("BSLightingShaderProperty", pack_shader(5, (1, 0.25, 0.04, 1), True)),
                   ("BSShaderTextureSet", textures)])
    return pack_sse_nif(blocks, strings, "BuildRingNif.py")


if __name__ == "__main__":
    (Path(__file__).resolve().parents[1] / "examples/ArcRing/ArcRing.nif").write_bytes(build())
